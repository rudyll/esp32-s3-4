/*
 * watchdog.c
 *
 * 独立 task 在 CPU 1 监控 LVGL 心跳。
 * - LVGL task 每秒调 watchdog_kick() 自增计数器
 * - watchdog task 每 2 秒检查计数；连续 16 秒无更新 → esp_restart()
 */

#include "watchdog.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_lcd_panel_rgb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "bsp/esp-bsp.h"
#include <stdatomic.h>

/* 从 BSP 拿 RGB panel handle 注册 VSYNC 回调 */
esp_lcd_panel_handle_t bsp_display_get_panel(void);

static const char *TAG = "watchdog";

#define CHECK_INTERVAL_MS    2000
#define STUCK_THRESHOLD      8       /* 8 × 2s = 16s 视为卡死 */
#define USER_RESET_HOLD_SEC  8       /* 屏幕盲触长按 8 秒 → 手动 esp_restart（白屏兜底） */

static _Atomic int s_kick_count = 0;
static _Atomic int s_vsync_count = 0;
static bool s_started = false;

/* RGB VSYNC ISR：每帧 +1。屏幕真的在被扫描出来才会触发。 */
static bool IRAM_ATTR on_vsync(esp_lcd_panel_handle_t panel,
                               const esp_lcd_rgb_panel_event_data_t *edata,
                               void *user_ctx)
{
    (void)panel; (void)edata; (void)user_ctx;
    atomic_fetch_add(&s_vsync_count, 1);
    return false;   /* false = no need to yield */
}


void watchdog_kick(void)
{
    atomic_fetch_add(&s_kick_count, 1);
}

static void watchdog_task(void *arg)
{
    (void)arg;
    int last_kick = atomic_load(&s_kick_count);
    int last_vsync = atomic_load(&s_vsync_count);
    int stuck_kick = 0;
    int stuck_vsync = 0;
    int press_secs = 0;     /* 用户长按累计时间（白屏盲触兜底） */

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(CHECK_INTERVAL_MS));

        /* 0. 用户长按重启（白屏兜底）：盲触屏幕任意位置 8 秒 → esp_restart。
         * 跑在 CPU 1，不依赖 LVGL timer，即使 LVGL 卡也能触发。
         * 读取 indev state（简单 enum 字段，跨核读不严格但 8 秒判定无影响）。 */
        lv_indev_t *indev = bsp_display_get_input_dev();
        if (indev && lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) {
            press_secs += CHECK_INTERVAL_MS / 1000;
            ESP_LOGI(TAG, "long-press counter %d/%d", press_secs, USER_RESET_HOLD_SEC);
            if (press_secs >= USER_RESET_HOLD_SEC) {
                ESP_LOGE(TAG, "User long-press %ds — esp_restart()", press_secs);
                vTaskDelay(pdMS_TO_TICKS(200));
                esp_restart();
            }
        } else {
            press_secs = 0;
        }

        /* 1. LVGL task 心跳：检测逻辑卡死 */
        int now_kick = atomic_load(&s_kick_count);
        if (now_kick == last_kick) {
            stuck_kick++;
            ESP_LOGW(TAG, "LVGL no kick %d/%d × 2s", stuck_kick, STUCK_THRESHOLD);
            if (stuck_kick >= STUCK_THRESHOLD) {
                ESP_LOGE(TAG, "LVGL stuck %ds — esp_restart()", stuck_kick * CHECK_INTERVAL_MS / 1000);
                vTaskDelay(pdMS_TO_TICKS(200));
                esp_restart();
            }
        } else {
            stuck_kick = 0;
            last_kick = now_kick;
        }

        /* 2. VSYNC 心跳：检测屏幕白屏（LVGL 正常但 RGB DMA 没扫描）。
         * 正常 60Hz → 每 2s ~120 个 VSYNC。完全没增长意味着 LCD 控制器死了。 */
        int now_vsync = atomic_load(&s_vsync_count);
        if (now_vsync == last_vsync) {
            stuck_vsync++;
            ESP_LOGW(TAG, "VSYNC no tick %d/%d × 2s", stuck_vsync, STUCK_THRESHOLD);
            if (stuck_vsync >= STUCK_THRESHOLD) {
                ESP_LOGE(TAG, "LCD VSYNC stuck %ds — esp_restart()", stuck_vsync * CHECK_INTERVAL_MS / 1000);
                vTaskDelay(pdMS_TO_TICKS(200));
                esp_restart();
            }
        } else {
            stuck_vsync = 0;
            last_vsync = now_vsync;
        }
    }
}

void watchdog_start(void)
{
    if (s_started) return;
    s_started = true;

    /* 注册 RGB VSYNC 回调（每帧扫描完触发） */
    esp_lcd_panel_handle_t panel = bsp_display_get_panel();
    if (panel) {
        esp_lcd_rgb_panel_event_callbacks_t cbs = {
            .on_vsync = on_vsync,
        };
        esp_err_t err = esp_lcd_rgb_panel_register_event_callbacks(panel, &cbs, NULL);
        ESP_LOGI(TAG, "RGB vsync cb register: %s", esp_err_to_name(err));
    } else {
        ESP_LOGW(TAG, "No LCD panel handle, VSYNC watchdog disabled");
    }

    /* CPU 1，与 LVGL（CPU 0）分离，确保 LVGL 卡也能跑 */
    xTaskCreatePinnedToCore(watchdog_task, "lvgl_wd", 3072, NULL, 5, NULL, 1);
    ESP_LOGI(TAG, "Watchdog started (threshold=%ds, CPU 1)",
             STUCK_THRESHOLD * CHECK_INTERVAL_MS / 1000);

    ESP_LOGI(TAG, "User-reset on long-press %ds armed", USER_RESET_HOLD_SEC);
}
