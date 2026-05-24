/*
 * ota.c
 */

#include "ota.h"

#include "esp_app_format.h"
#include "esp_app_desc.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_crt_bundle.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdatomic.h>

static const char *TAG = "ota";

static _Atomic ota_state_t s_state    = OTA_STATE_IDLE;
static _Atomic int          s_progress = 0;
static char                 s_msg[96]  = {0};
static char                 s_url[256] = {0};

void ota_init(void)
{
    /* 把当前 app 标记为已验证，防止 bootloader 把我们 rollback 掉。
     * 只在 CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y 时有意义。 */
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(running, &state) == ESP_OK) {
        ESP_LOGI(TAG, "running partition: %s, state=%d", running->label, state);
        if (state == ESP_OTA_IMG_PENDING_VERIFY) {
            esp_ota_mark_app_valid_cancel_rollback();
            ESP_LOGI(TAG, "marked app as valid (rollback canceled)");
        }
    }
    const esp_app_desc_t *desc = esp_app_get_description();
    ESP_LOGI(TAG, "version: %s, build time: %s %s",
             desc->version, desc->date, desc->time);
}

static void ota_task(void *arg)
{
    (void)arg;

    esp_http_client_config_t http_cfg = {
        .url               = s_url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms        = 15000,
        .keep_alive_enable = true,
    };
    esp_https_ota_config_t ota_cfg = {
        .http_config = &http_cfg,
    };

    atomic_store(&s_state, OTA_STATE_CONNECTING);
    atomic_store(&s_progress, 0);
    ESP_LOGI(TAG, "begin: %s", s_url);

    esp_https_ota_handle_t handle = NULL;
    esp_err_t err = esp_https_ota_begin(&ota_cfg, &handle);
    if (err != ESP_OK) {
        snprintf(s_msg, sizeof(s_msg), "begin fail: %s", esp_err_to_name(err));
        ESP_LOGE(TAG, "%s", s_msg);
        atomic_store(&s_state, OTA_STATE_ERROR);
        vTaskDelete(NULL);
        return;
    }

    esp_app_desc_t new_desc;
    if (esp_https_ota_get_img_desc(handle, &new_desc) == ESP_OK) {
        ESP_LOGI(TAG, "new image: %s (size %d)", new_desc.version,
                 esp_https_ota_get_image_size(handle));
    }

    atomic_store(&s_state, OTA_STATE_DOWNLOADING);
    int total_size = esp_https_ota_get_image_size(handle);

    while (1) {
        err = esp_https_ota_perform(handle);
        if (err != ESP_ERR_HTTPS_OTA_IN_PROGRESS) break;
        if (total_size > 0) {
            int done = esp_https_ota_get_image_len_read(handle);
            atomic_store(&s_progress, done * 100 / total_size);
        }
    }

    if (!esp_https_ota_is_complete_data_received(handle) || err != ESP_OK) {
        snprintf(s_msg, sizeof(s_msg), "download fail: %s", esp_err_to_name(err));
        ESP_LOGE(TAG, "%s", s_msg);
        esp_https_ota_abort(handle);
        atomic_store(&s_state, OTA_STATE_ERROR);
        vTaskDelete(NULL);
        return;
    }

    atomic_store(&s_state, OTA_STATE_VERIFYING);
    atomic_store(&s_progress, 100);
    err = esp_https_ota_finish(handle);
    if (err != ESP_OK) {
        snprintf(s_msg, sizeof(s_msg), "finish fail: %s", esp_err_to_name(err));
        ESP_LOGE(TAG, "%s", s_msg);
        atomic_store(&s_state, OTA_STATE_ERROR);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "OTA OK, rebooting...");
    atomic_store(&s_state, OTA_STATE_REBOOTING);
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

esp_err_t ota_start(const char *url)
{
    if (!url || !url[0]) return ESP_ERR_INVALID_ARG;
    if (atomic_load(&s_state) != OTA_STATE_IDLE &&
        atomic_load(&s_state) != OTA_STATE_ERROR) {
        ESP_LOGW(TAG, "OTA already in progress (state=%d)", atomic_load(&s_state));
        return ESP_ERR_INVALID_STATE;
    }
    strncpy(s_url, url, sizeof(s_url) - 1);
    s_url[sizeof(s_url) - 1] = '\0';
    s_msg[0] = '\0';

    /* 4 KB 栈 + CPU 1，prio 5（与 LVGL 同级），不抢 BSP/触摸 */
    BaseType_t r = xTaskCreatePinnedToCore(ota_task, "ota", 8192, NULL, 5, NULL, 1);
    if (r != pdPASS) {
        ESP_LOGE(TAG, "ota task create fail");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

ota_state_t ota_get_state(void)    { return atomic_load(&s_state); }
int         ota_get_progress(void) { return atomic_load(&s_progress); }
const char *ota_get_message(void)  { return s_msg; }
