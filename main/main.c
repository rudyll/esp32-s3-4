/*
 * Smart Door Panel - main entry
 *
 * Phase 1.4 流程：
 *   1. NVS 初始化
 *   2. BSP 起屏（先把屏点亮，让用户看到开机画面）
 *   3. door_control 初始化
 *   4. wifi_manager 启动（阻塞直到连上或决定要配网）
 *   5. UI：根据状态走主 UI 还是配网引导页
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "driver/i2c_master.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"

#include "ui/ui_main.h"
#include "ui/ui_status_indicator.h"
#include "ui/page_wifi_setup.h"
#include "services/door_control.h"
#include "services/wifi_manager.h"
#include "services/ha_state.h"
#include "services/watchdog.h"
#include "services/idle_screen.h"
#include "services/boot_orchestrator.h"
#include "services/sd_card.h"
#include "services/ha_creds.h"
#include "services/ota.h"
#include "lvgl.h"

static const char *TAG = "main";

/* LVGL 心跳 timer：每 1 秒喂 watchdog，与具体页面无关。
 * 必须存在，否则配网模式或任何不创建 page_home 的状态下 watchdog 会误判卡死。 */
static void lvgl_alive_cb(lv_timer_t *t)
{
    (void)t;
    watchdog_kick();
}

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void app_main(void)
{
    ESP_LOGI(TAG, "Smart Door Panel boot");

    init_nvs();

    /* HA state 缓存先 init（UI 创建时 page_home 会立刻调 ha_state_watch） */
    ha_state_init();

    /* I2C bus 预初始化 + reset：上次崩溃 / 软件 reset 可能让 GT911 或继电器板
     * 把 SDA stuck-low，下次 boot 第一个 I2C 设备（CH32V003）就会失败。
     * i2c_master_bus_reset 拉 9 个 SCL 脉冲解锁 stuck slave。 */
    extern esp_err_t bsp_i2c_init(void);
    bsp_i2c_init();
    i2c_master_bus_handle_t i2c_bus = bsp_i2c_get_handle();
    if (i2c_bus) {
        i2c_master_bus_reset(i2c_bus);
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    /* Phase 6.1 — 冷启动白屏根治尝试：
     * RTS reset 后 ESP 重启但 LCD 控制器/RGB DMA 不掉电会有残留状态致白屏。
     * BSP_SYS_EN 是 IO 扩展引脚，控制某些外设电源。主动 cycle 让 LCD 完整断电再上电。
     * 安全：SYS_EN 不控制 ESP 自身电源（IO 扩展由 ESP 控制，不循环依赖）。 */
    esp_io_expander_handle_t expander = bsp_io_expander_init();
    if (expander) {
        esp_io_expander_set_dir(expander, BSP_SYS_EN, IO_EXPANDER_OUTPUT);
        esp_io_expander_set_level(expander, BSP_SYS_EN, 0);   /* 外设断电 */
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_io_expander_set_level(expander, BSP_SYS_EN, 1);   /* 重新上电 */
        vTaskDelay(pdMS_TO_TICKS(200));
        ESP_LOGI(TAG, "SYS_EN power-cycle done");
    }

    /* 起屏（先给视觉反馈） */
    bsp_display_start();
    bsp_display_backlight_on();
    ESP_LOGI(TAG, "BSP started");

    /* SD 卡路线放弃（板子 SDMMC 握手 ACMD41 一直 timeout，硬件原因未明）。
     * 字体和农历数据改为编译进 flash。sd_card.c/h 保留以备后用。 */
    /* sd_card_init(); */

    /* 继电器（无硬件时静默失败） */
    door_control_init();

    /* HA 凭证从 NVS 装载（首次开机或被擦过为空）。
     * 注：HA URL/token 不再编译进固件，全运行时从 NVS 取，保证 OTA 安全。 */
    ha_creds_init();

    /* OTA：标记当前 app 已验证（取消 rollback 计时），打印版本 */
    ota_init();

    /* 配齐 = WiFi 凭证 + HA URL/token 都有。任一缺失 → 进 AP 配网。 */
    bool has_wifi = wifi_manager_has_credentials();
    bool has_ha   = ha_creds_is_configured();
    bool has_creds = has_wifi && has_ha;
    ESP_LOGI(TAG, "creds check: wifi=%d ha=%d → full=%d", has_wifi, has_ha, has_creds);

    bsp_display_lock(0);
    /* 不依赖具体页面的 watchdog 心跳 timer */
    lv_timer_create(lvgl_alive_cb, 1000, NULL);
    if (has_creds) {
        ESP_LOGI(TAG, "Showing main UI (slow-boot mode)");
        ui_main_init();
        ui_status_indicator_create();
    } else {
        ESP_LOGI(TAG, "Need config (wifi=%d ha=%d) — provisioning AP", has_wifi, has_ha);
        wifi_manager_init();   /* 阻塞，进配网 */
        page_wifi_setup_create(wifi_manager_get_ap_ssid());
    }
    bsp_display_unlock();

    /* LVGL 卡死自愈：16s 无心跳 → esp_restart() */
    watchdog_start();

    if (has_creds) {
        idle_screen_start();
        /* 时间表：T+15s WiFi → T+30s SNTP → T+45s bootstrap → T+60s WS */
        boot_orchestrator_start();
    }

    ESP_LOGI(TAG, "Ready. has_creds=%d door_ready=%d",
             has_creds, door_control_is_ready());

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
