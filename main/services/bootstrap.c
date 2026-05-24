/*
 * bootstrap.c
 *
 * HA 全量状态初值化：HTTP GET /api/states → strstr 流式提取 →
 * 仅对关心的 prefix 调 ha_state_update，避免 600+ entity 全量更新风暴。
 *
 * 之前的 cJSON 全量 parse 方案被禁用：100KB+ JSON parse 占 CPU + 大量
 * ha_state_update 风暴让 LVGL 卡死。strstr 方案快 100×，且 prefix 过滤
 * 把 update 数量从 600 降到 ~70，且每批 yield CPU。
 */

#include "bootstrap.h"
#include "ha_state.h"
#include "ha_creds.h"

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "bootstrap";

#define MAX_RESP_SIZE   (512 * 1024)

static char *s_resp_buf = NULL;
static int s_resp_len = 0;

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
        if (s_resp_len + evt->data_len < MAX_RESP_SIZE) {
            memcpy(s_resp_buf + s_resp_len, evt->data, evt->data_len);
            s_resp_len += evt->data_len;
        }
    }
    return ESP_OK;
}

/* 检查 entity_id 前缀是否是我们关心的（其它直接丢弃，避免风暴） */
static inline bool entity_is_interesting(const char *eid)
{
    return (strncmp(eid, "light.",        6)  == 0
         || strncmp(eid, "climate.",      8)  == 0
         || strncmp(eid, "weather.",      8)  == 0
         || strncmp(eid, "sensor.ke_ting", 14) == 0
         || strncmp(eid, "media_player.", 13) == 0);
}

static int parse_and_update(void)
{
    if (s_resp_len <= 0) return 0;
    s_resp_buf[s_resp_len] = '\0';

    const char *p = s_resp_buf;
    int scanned = 0, updated = 0;

    while ((p = strstr(p, "\"entity_id\":\"")) != NULL) {
        p += 13;
        const char *eid_end = strchr(p, '"');
        if (!eid_end || eid_end - p >= 63) break;
        char eid[64];
        memcpy(eid, p, eid_end - p);
        eid[eid_end - p] = '\0';
        p = eid_end + 1;
        scanned++;

        /* prefix 过滤前的 strstr "state" 也省掉对不关心 entity 的工作 */
        if (!entity_is_interesting(eid)) continue;

        const char *st_p = strstr(p, "\"state\":\"");
        if (!st_p) break;
        st_p += 9;
        const char *st_end = strchr(st_p, '"');
        if (!st_end || st_end - st_p >= 31) continue;
        char st[32];
        memcpy(st, st_p, st_end - st_p);
        st[st_end - st_p] = '\0';

        ha_state_update(eid, st);
        updated++;

        /* 每 20 个 entity yield 一次 CPU，让 LVGL 不被长时阻塞 */
        if ((updated & 0x1F) == 0) vTaskDelay(pdMS_TO_TICKS(15));
    }

    ESP_LOGI(TAG, "bootstrap: scanned=%d updated=%d", scanned, updated);
    return updated;
}

static void bootstrap_task(void *arg)
{
    (void)arg;
    /* 时序由 boot_orchestrator 控制（T=45s 才被启动），这里不再内部延时 */

    s_resp_buf = heap_caps_malloc(MAX_RESP_SIZE, MALLOC_CAP_SPIRAM);
    if (!s_resp_buf) {
        ESP_LOGE(TAG, "PSRAM alloc fail");
        vTaskDelete(NULL);
        return;
    }
    s_resp_len = 0;

    if (!ha_creds_is_configured()) {
        ESP_LOGW(TAG, "HA creds not in NVS, skip bootstrap");
        free(s_resp_buf); s_resp_buf = NULL;
        vTaskDelete(NULL);
        return;
    }
    char url[160];
    snprintf(url, sizeof(url), "%s/api/states", ha_creds_http_base());
    char auth[HA_TOKEN_MAX + 16];
    snprintf(auth, sizeof(auth), "Bearer %s", ha_creds_token());

    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = http_event_handler,
        .timeout_ms = 15000,
        .buffer_size = 4096,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_http_client_set_header(client, "Authorization", auth);
    esp_http_client_set_header(client, "Content-Type", "application/json");

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    ESP_LOGI(TAG, "GET /api/states: status=%d body=%d bytes err=%s",
             status, s_resp_len, esp_err_to_name(err));

    if (err == ESP_OK && status == 200 && s_resp_len > 0) {
        parse_and_update();
    }

    free(s_resp_buf);
    s_resp_buf = NULL;
    vTaskDelete(NULL);
}

void bootstrap_start(void)
{
    /* CPU 1，prio 3（低于 LVGL）。strstr 提取轻量，update 分批 yield。 */
    xTaskCreatePinnedToCore(bootstrap_task, "ha_boot", 6144, NULL, 3, NULL, 1);
}
