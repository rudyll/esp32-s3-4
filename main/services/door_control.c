/*
 * door_control.c
 */

#include "door_control.h"
#include "xl9535.h"
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "door";

#define RELAY_PULSE_MS    500   /* 继电器吸合时长 */

static xl9535_handle_t s_xl9535 = NULL;
static esp_timer_handle_t s_pulse_off_timer = NULL;

static void pulse_off_cb(void *arg)
{
    (void)arg;
    if (!s_xl9535) return;
    /* 关键：OFF 一定要成功！I2C bus 偶尔卡，关不掉会让继电器一直保持开锁。
     * 失败立即 bus_reset 然后重试，最多 5 次（~250ms 总耗时）。 */
    for (int attempt = 0; attempt < 5; ++attempt) {
        esp_err_t err = xl9535_set_p0_0(s_xl9535, 0);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Door pulse complete%s", attempt > 0 ? " (after retry)" : "");
            return;
        }
        ESP_LOGW(TAG, "relay OFF fail attempt %d: %s — bus_reset",
                 attempt + 1, esp_err_to_name(err));
        i2c_master_bus_reset(bsp_i2c_get_handle());
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    ESP_LOGE(TAG, "relay OFF FAILED after 5 attempts — door may be stuck open!");
}

esp_err_t door_control_init(void)
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) {
        ESP_LOGE(TAG, "BSP I2C bus not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = xl9535_init(bus, XL9535_DEFAULT_ADDR, &s_xl9535);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "XL9535 init failed: %s (relay module not connected?)", esp_err_to_name(err));
        s_xl9535 = NULL;   /* 标记硬件未就绪，但继续启动 */
        return err;
    }

    /* 用 esp_timer 让脉冲释放不阻塞调用线程（避免 LVGL 卡 500ms） */
    const esp_timer_create_args_t args = {
        .callback = pulse_off_cb,
        .name = "door_pulse_off",
    };
    err = esp_timer_create(&args, &s_pulse_off_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_timer_create failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "Door control ready");
    return ESP_OK;
}

bool door_control_is_ready(void)
{
    return s_xl9535 != NULL;
}

esp_err_t door_open(void)
{
    if (!s_xl9535) {
        ESP_LOGW(TAG, "door_open called but relay not ready (no hardware)");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Opening door (pulse %dms)", RELAY_PULSE_MS);

    esp_err_t err = xl9535_set_p0_0(s_xl9535, 1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "relay ON failed: %s", esp_err_to_name(err));
        return err;
    }

    /* 异步在 esp_timer 线程里释放继电器，立即返回让 UI 渲染反馈 */
    esp_timer_stop(s_pulse_off_timer);   /* 重复点击时复位计时 */
    return esp_timer_start_once(s_pulse_off_timer, (uint64_t)RELAY_PULSE_MS * 1000);
}
