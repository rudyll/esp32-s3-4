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
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "ha_ws_client.h"
#include "lwip/netdb.h"
#include <time.h>
#include <string.h>
#include <stdatomic.h>

static const char *TAG = "ota";

static _Atomic ota_state_t s_state    = OTA_STATE_IDLE;
static _Atomic int          s_progress = 0;
static char                 s_msg[96]  = {0};
static char                 s_url[256] = {0};

void ota_init(void)
{
    /* TLS/OTA 失败时 mbedtls 在 WARN 级别打错误码，开 INFO 才能在监视器看到 */
    esp_log_level_set("esp-tls",       ESP_LOG_INFO);
    esp_log_level_set("esp-tls-mbedtls", ESP_LOG_INFO);
    esp_log_level_set("esp_https_ota", ESP_LOG_INFO);
    esp_log_level_set("HTTP_CLIENT",   ESP_LOG_INFO);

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

/* 失败收尾：保存错误 → 重启 WS → 删任务。所有 error 分支共用。 */
static void ota_fail_and_exit(const char *fmt, esp_err_t err)
{
    snprintf(s_msg, sizeof(s_msg), fmt, esp_err_to_name(err));
    ESP_LOGE(TAG, "%s", s_msg);
    atomic_store(&s_state, OTA_STATE_ERROR);
    /* OTA 失败前已 ha_ws_stop 释放堆；这里恢复 WS，否则 HA 永久断连 */
    ha_ws_start();
    vTaskDeleteWithCaps(NULL);
}

static void ota_task(void *arg)
{
    (void)arg;

    esp_http_client_config_t http_cfg = {
        .url               = s_url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms        = 30000,        /* 跨境 TLS 握手可以很慢 */
        .keep_alive_enable = true,
        .buffer_size       = 4096,
        .buffer_size_tx    = 1024,
    };
    esp_https_ota_config_t ota_cfg = {
        .http_config = &http_cfg,
    };

    atomic_store(&s_state, OTA_STATE_CONNECTING);
    atomic_store(&s_progress, 0);

    /* === 预检 1：时间是否同步（GitHub 证书校验需要真实时间）。
     *      预检都跑在 ha_ws_stop 之前，失败直接 ERROR 退出，WS 不动。 === */
    time_t now = time(NULL);
    if (now < 1700000000) {   /* 2023-11-14 之前 = SNTP 未同步 */
        snprintf(s_msg, sizeof(s_msg), "time not synced (epoch=%lld), wait SNTP first",
                 (long long)now);
        ESP_LOGE(TAG, "%s", s_msg);
        atomic_store(&s_state, OTA_STATE_ERROR);
        vTaskDeleteWithCaps(NULL);
        return;
    }
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    ESP_LOGI(TAG, "system time: %04d-%02d-%02d %02d:%02d:%02d",
             tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
             tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);

    /* === 预检 2：能否解析 github.com === */
    struct hostent *he = gethostbyname("github.com");
    if (!he) {
        snprintf(s_msg, sizeof(s_msg), "DNS fail: cannot resolve github.com");
        ESP_LOGE(TAG, "%s", s_msg);
        atomic_store(&s_state, OTA_STATE_ERROR);
        vTaskDeleteWithCaps(NULL);
        return;
    }
    ESP_LOGI(TAG, "DNS OK: github.com -> %d.%d.%d.%d",
             ((uint8_t*)he->h_addr_list[0])[0], ((uint8_t*)he->h_addr_list[0])[1],
             ((uint8_t*)he->h_addr_list[0])[2], ((uint8_t*)he->h_addr_list[0])[3]);

    /* 释放 HA WS TLS 上下文（~30KB internal heap），给 mbedtls 握手腾空间。
     * OTA 成功会重启，失败用户可手动重启面板或等 WS 重连。 */
    ha_ws_stop();
    vTaskDelay(pdMS_TO_TICKS(500));  /* 给底层 socket close 一点时间 */

    ESP_LOGI(TAG, "heap after WS stop: internal=%u, largest=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "begin: %s", s_url);

    esp_https_ota_handle_t handle = NULL;
    esp_err_t err = esp_https_ota_begin(&ota_cfg, &handle);
    if (err != ESP_OK) {
        ota_fail_and_exit("begin fail: %s", err);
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
        esp_https_ota_abort(handle);
        ota_fail_and_exit("download fail: %s", err);
        return;
    }

    atomic_store(&s_state, OTA_STATE_VERIFYING);
    atomic_store(&s_progress, 100);
    err = esp_https_ota_finish(handle);
    if (err != ESP_OK) {
        ota_fail_and_exit("finish fail: %s", err);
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

    ESP_LOGI(TAG, "heap before OTA: internal=%u, spiram=%u, largest_internal=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    /* 栈分配到 PSRAM（8KB internal RAM 已经吃紧，WS + LVGL 拿走了大头）。
     * TCB 仍在 internal RAM，但只占 ~400 字节。 */
    BaseType_t r = xTaskCreatePinnedToCoreWithCaps(
        ota_task, "ota", 8192, NULL, 5, NULL, 1, MALLOC_CAP_SPIRAM);
    if (r != pdPASS) {
        ESP_LOGE(TAG, "ota task create fail (NO_MEM): internal_free=%u largest=%u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

ota_state_t ota_get_state(void)    { return atomic_load(&s_state); }
int         ota_get_progress(void) { return atomic_load(&s_progress); }
const char *ota_get_message(void)  { return s_msg; }
