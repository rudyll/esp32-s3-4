/*
 * music_cover.c — 实现。
 *
 * 流程：
 *   ha_ws_client → music_cover_set_url(path) → 信号量唤醒 worker
 *   worker: HTTP GET（PSRAM 缓冲，~100KB cap）→ esp_new_jpeg 解码到 RGB565
 *          (200×200 强制 scale，与显示尺寸匹配) → 切换双缓冲 active 指针 → version++
 *   page_music poll: 每 1s 检查 version；变了 lv_image_set_src 刷新（仅指针切，不拷贝）
 *
 * 双缓冲 = 两块 80KB PSRAM。LVGL 在用 buffer A 时，worker 写 buffer B；
 * 写完原子切 dsc.data。LVGL 下一帧自然采用新指针，旧 frame 也不会被破坏。
 */

#include "music_cover.h"
#include "wifi_manager.h"
#include "ha_creds.h"

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdatomic.h>

static const char *TAG = "music_cover";

#define URL_MAX         256
#define COVER_BUF_SIZE  (MUSIC_COVER_W * MUSIC_COVER_H * 2)   /* RGB565 LE */
#define JPEG_BUF_MAX    (96 * 1024)                            /* HA proxy 封面 JPEG 上限 */

static bool             s_initialized = false;
static SemaphoreHandle_t s_url_mutex  = NULL;
static SemaphoreHandle_t s_url_sem    = NULL;
static char             s_pending_url[URL_MAX] = {0};
static char             s_last_url[URL_MAX]    = {0};
static uint8_t         *s_jpeg_buf = NULL;
static int              s_jpeg_buf_len = 0;
static uint8_t         *s_rgb_a = NULL;
static uint8_t         *s_rgb_b = NULL;
static _Atomic uint32_t s_version = 0;
static lv_image_dsc_t   s_dsc = {0};

/* HTTP 下载回调：累加到 s_jpeg_buf */
static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
        if (s_jpeg_buf_len + evt->data_len < JPEG_BUF_MAX) {
            memcpy(s_jpeg_buf + s_jpeg_buf_len, evt->data, evt->data_len);
            s_jpeg_buf_len += evt->data_len;
        } else {
            ESP_LOGW(TAG, "JPEG > %d KB, truncating", JPEG_BUF_MAX / 1024);
        }
    }
    return ESP_OK;
}

/* 下载 + 解码一次。成功则切换 active buffer 并 bump version。 */
static bool download_and_decode(const char *url_path)
{
    if (!ha_creds_is_configured()) return false;

    /* 1. 拼完整 URL */
    char full_url[URL_MAX + 64];
    snprintf(full_url, sizeof(full_url), "%s%s", ha_creds_http_base(), url_path);
    char auth[HA_TOKEN_MAX + 16];
    snprintf(auth, sizeof(auth), "Bearer %s", ha_creds_token());

    /* 2. HTTP GET */
    s_jpeg_buf_len = 0;
    esp_http_client_config_t cfg = {
        .url = full_url,
        .event_handler = http_event_handler,
        .timeout_ms = 8000,
        .buffer_size = 4096,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_http_client_set_header(client, "Authorization", auth);
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || status != 200 || s_jpeg_buf_len < 100) {
        ESP_LOGW(TAG, "HTTP fail: err=%s status=%d len=%d",
                 esp_err_to_name(err), status, s_jpeg_buf_len);
        return false;
    }
    ESP_LOGI(TAG, "downloaded %d bytes", s_jpeg_buf_len);

    /* 3. JPEG 解码 → RGB565 BE（板子 RGB 屏 LVGL 是 byte-swapped 565，LE 会显示偏红） */
    jpeg_dec_config_t dec_cfg = DEFAULT_JPEG_DEC_CONFIG();
    dec_cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_BE;
    dec_cfg.scale.width  = MUSIC_COVER_W;
    dec_cfg.scale.height = MUSIC_COVER_H;
    jpeg_dec_handle_t dec = NULL;
    if (jpeg_dec_open(&dec_cfg, &dec) != JPEG_ERR_OK) {
        ESP_LOGW(TAG, "jpeg_dec_open fail");
        return false;
    }

    /* 选 inactive buffer 写入 */
    uint32_t cur_ver = atomic_load(&s_version);
    uint8_t *target = (s_dsc.data == s_rgb_a) ? s_rgb_b : s_rgb_a;
    if (cur_ver == 0) target = s_rgb_a;   /* 第一次都用 A */

    jpeg_dec_io_t io = {
        .inbuf = s_jpeg_buf,
        .inbuf_len = s_jpeg_buf_len,
        .outbuf = target,
        .out_size = COVER_BUF_SIZE,
    };
    jpeg_dec_header_info_t info = {0};
    bool ok = false;
    if (jpeg_dec_parse_header(dec, &io, &info) == JPEG_ERR_OK
     && jpeg_dec_process(dec, &io) == JPEG_ERR_OK) {
        ESP_LOGI(TAG, "decoded %ux%u -> %dx%d (RGB565 LE)",
                 info.width, info.height, MUSIC_COVER_W, MUSIC_COVER_H);
        ok = true;
    } else {
        ESP_LOGW(TAG, "jpeg decode fail");
    }
    jpeg_dec_close(dec);

    if (ok) {
        /* 原子切换 active：单指针赋值，对齐 PSRAM 地址。LVGL 下一帧读到新地址。 */
        s_dsc.data = target;
        atomic_fetch_add(&s_version, 1);
    }
    return ok;
}

static void cover_task(void *arg)
{
    (void)arg;
    char url[URL_MAX];

    while (1) {
        /* 等 URL 信号；信号量是 binary（多次 give 视为一次） */
        xSemaphoreTake(s_url_sem, portMAX_DELAY);

        /* WiFi 还没起就调 HTTP 会让 lwIP assert，跳过这次信号 */
        if (!wifi_manager_is_connected()) {
            ESP_LOGW(TAG, "set_url received but WiFi down, skip");
            continue;
        }

        /* 取最新 URL */
        xSemaphoreTake(s_url_mutex, portMAX_DELAY);
        strncpy(url, s_pending_url, URL_MAX - 1);
        url[URL_MAX - 1] = '\0';
        xSemaphoreGive(s_url_mutex);

        if (!url[0])                        continue;
        if (strcmp(url, s_last_url) == 0)   continue;   /* 同一首歌跳过 */

        ESP_LOGI(TAG, "fetch %s", url);
        if (download_and_decode(url)) {
            strncpy(s_last_url, url, URL_MAX - 1);
            s_last_url[URL_MAX - 1] = '\0';
        }
        /* 失败保留 s_last_url 不变，下次 set_url 触发同一 URL 时会重试 */
    }
}

esp_err_t music_cover_init(void)
{
    if (s_initialized) return ESP_OK;
    ESP_LOGI(TAG, "init: PSRAM free=%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    s_url_mutex = xSemaphoreCreateMutex();
    s_url_sem   = xSemaphoreCreateBinary();
    if (!s_url_mutex || !s_url_sem) {
        ESP_LOGE(TAG, "mutex/sem alloc fail");
        return ESP_ERR_NO_MEM;
    }

    /* PSRAM 16-byte aligned 缓冲。esp_new_jpeg 要求 outbuf 16-byte aligned。 */
    s_jpeg_buf = heap_caps_aligned_alloc(16, JPEG_BUF_MAX,    MALLOC_CAP_SPIRAM);
    s_rgb_a    = heap_caps_aligned_alloc(16, COVER_BUF_SIZE,  MALLOC_CAP_SPIRAM);
    s_rgb_b    = heap_caps_aligned_alloc(16, COVER_BUF_SIZE,  MALLOC_CAP_SPIRAM);
    if (!s_jpeg_buf || !s_rgb_a || !s_rgb_b) {
        ESP_LOGE(TAG, "PSRAM alloc fail (jpeg=%p rgb_a=%p rgb_b=%p)",
                 s_jpeg_buf, s_rgb_a, s_rgb_b);
        if (s_jpeg_buf) { heap_caps_free(s_jpeg_buf); s_jpeg_buf = NULL; }
        if (s_rgb_a)    { heap_caps_free(s_rgb_a);    s_rgb_a = NULL; }
        if (s_rgb_b)    { heap_caps_free(s_rgb_b);    s_rgb_b = NULL; }
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "PSRAM alloc ok: jpeg %u KB, rgb 2×%u KB",
             (unsigned)(JPEG_BUF_MAX/1024), (unsigned)(COVER_BUF_SIZE/1024));

    /* 初始化 dsc 为占位图（指向 rgb_a，但未解码，纯灰色填充） */
    memset(s_rgb_a, 0x80, COVER_BUF_SIZE);   /* RGB565 中性灰 */
    s_dsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
    s_dsc.header.cf     = LV_COLOR_FORMAT_RGB565;
    s_dsc.header.w      = MUSIC_COVER_W;
    s_dsc.header.h      = MUSIC_COVER_H;
    s_dsc.header.stride = MUSIC_COVER_W * 2;
    s_dsc.data_size     = COVER_BUF_SIZE;
    s_dsc.data          = s_rgb_a;

    /* worker：CPU 1，prio 2（低于 LVGL 的 5，避免抢） */
    BaseType_t tok = xTaskCreatePinnedToCore(cover_task, "cover", 6144, NULL, 2, NULL, 1);
    if (tok != pdPASS) {
        ESP_LOGE(TAG, "worker task create fail");
        return ESP_ERR_NO_MEM;
    }
    s_initialized = true;
    ESP_LOGI(TAG, "init ok");
    return ESP_OK;
}

/* 一次性 entity_picture 抓取任务：GET /api/states/{entity_id} → 提取 attribute → set_url */
typedef struct {
    char *state_buf;
    int   state_len;
} entity_state_ctx_t;

static esp_err_t state_http_handler(esp_http_client_event_t *evt)
{
    entity_state_ctx_t *ctx = (entity_state_ctx_t *)evt->user_data;
    if (!ctx) return ESP_OK;
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
        const int cap = 8192;
        if (ctx->state_len + evt->data_len < cap) {
            memcpy(ctx->state_buf + ctx->state_len, evt->data, evt->data_len);
            ctx->state_len += evt->data_len;
        }
    }
    return ESP_OK;
}

/* WiFi 还没起就调 lwIP HTTP 会触发 assert (Invalid mbox)。等到 WiFi 连上才动手。 */
static bool wait_wifi(int max_seconds)
{
    for (int i = 0; i < max_seconds; ++i) {
        if (wifi_manager_is_connected()) return true;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    return wifi_manager_is_connected();
}

static void fetch_entity_task(void *arg)
{
    char *entity_id = (char *)arg;
    if (!wait_wifi(90)) {
        ESP_LOGW(TAG, "WiFi never up, abort entity fetch");
        free(entity_id);
        vTaskDelete(NULL);
        return;
    }
    char *buf = heap_caps_malloc(8192, MALLOC_CAP_SPIRAM);
    if (!buf) goto cleanup;

    entity_state_ctx_t ctx = { .state_buf = buf, .state_len = 0 };
    char url[256];
    snprintf(url, sizeof(url), "%s/api/states/%s", ha_creds_http_base(), entity_id);
    char auth[HA_TOKEN_MAX + 16];
    snprintf(auth, sizeof(auth), "Bearer %s", ha_creds_token());

    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = state_http_handler,
        .user_data = &ctx,
        .timeout_ms = 5000,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_http_client_set_header(client, "Authorization", auth);
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err == ESP_OK && status == 200 && ctx.state_len > 0) {
        buf[ctx.state_len < 8191 ? ctx.state_len : 8191] = '\0';
        const char *ep = strstr(buf, "\"entity_picture\":\"");
        if (ep) {
            ep += 18;
            const char *end = strchr(ep, '"');
            if (end && end - ep < 255) {
                char path[256];
                memcpy(path, ep, end - ep);
                path[end - ep] = '\0';
                ESP_LOGI(TAG, "initial entity_picture = %s", path);
                music_cover_set_url(path);
            }
        } else {
            ESP_LOGI(TAG, "no entity_picture in %s state", entity_id);
        }
    } else {
        ESP_LOGW(TAG, "fetch entity %s fail: err=%s status=%d",
                 entity_id, esp_err_to_name(err), status);
    }
    free(buf);

cleanup:
    free(entity_id);
    vTaskDelete(NULL);
}

void music_cover_fetch_entity(const char *entity_id)
{
    if (!s_initialized || !entity_id) return;
    char *eid = strdup(entity_id);
    if (!eid) return;
    xTaskCreatePinnedToCore(fetch_entity_task, "cover_fetch", 4096, eid, 2, NULL, 1);
}

void music_cover_set_url(const char *url_path)
{
    if (!s_initialized || !url_path || !url_path[0]) return;
    xSemaphoreTake(s_url_mutex, portMAX_DELAY);
    strncpy(s_pending_url, url_path, URL_MAX - 1);
    s_pending_url[URL_MAX - 1] = '\0';
    xSemaphoreGive(s_url_mutex);
    xSemaphoreGive(s_url_sem);
}

const lv_image_dsc_t *music_cover_get_dsc(uint32_t *version_out)
{
    if (version_out) *version_out = atomic_load(&s_version);
    return s_initialized ? &s_dsc : NULL;
}
