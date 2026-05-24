/*
 * ha_ws_client.c
 *
 * HA WebSocket 客户端 + auth handshake + call_service。
 * 基于 esp_websocket_client（自动重连）+ cJSON。
 */

#include "ha_ws_client.h"
#include "ha_state.h"
#include "media_state.h"
#include "music_cover.h"
#include "ha_creds.h"

#include "esp_websocket_client.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "cJSON.h"
#include <string.h>
#include <stdatomic.h>
#include <stdlib.h>

static const char *TAG = "ha_ws";

static esp_websocket_client_handle_t s_client = NULL;
static _Atomic ha_ws_state_t s_state = HA_WS_DISCONNECTED;
static _Atomic uint32_t s_next_id = 1;     /* HA WS 协议要求消息 id 从 1 开始 */

static ha_ws_state_cb_t s_state_cb = NULL;
static void *s_state_cb_user = NULL;

/* WS frame 拼接缓冲（HA get_states 全量响应可 >100KB，esp_websocket_client
 * 单个 EVENT_DATA 不超过 buffer_size，需要按 payload_offset/payload_len 拼接） */
#define MSG_BUF_CAP     (256 * 1024)
static uint8_t *s_msg_buf = NULL;
static int s_msg_buf_len = 0;

/* get_states 的命令 id，收到对应 result 时一次性 bootstrap ha_state cache */
static uint32_t s_get_states_id = 0;

/* media metadata 来源实体（MA），仅这个实体推送时才提取 title/artist/position */
static char s_metadata_entity[64] = "";

void ha_ws_set_metadata_entity(const char *entity_id)
{
    if (!entity_id) { s_metadata_entity[0] = '\0'; return; }
    strncpy(s_metadata_entity, entity_id, sizeof(s_metadata_entity) - 1);
    s_metadata_entity[sizeof(s_metadata_entity) - 1] = '\0';
}

/* auth 超时：进入 AUTHENTICATING 后启动，30s 内未 CONNECTED 就硬重建 client。
 * 比 close+auto_reconnect 更彻底（HA 端 zombie 连接需要完整 TCP 断开才释放）。 */
static esp_timer_handle_t s_auth_timeout = NULL;
static esp_timer_handle_t s_hard_restart_timer = NULL;

static void hard_restart_cb(void *arg)
{
    (void)arg;
    ESP_LOGW(TAG, "hard restart: destroy + reinit ws client");
    if (s_client) {
        esp_websocket_client_stop(s_client);
        esp_websocket_client_destroy(s_client);
        s_client = NULL;
    }
    atomic_store(&s_state, HA_WS_DISCONNECTED);
    /* 重建 + start（ha_ws_start 已做 idempotent 检查） */
    ha_ws_start();
}

static void auth_timeout_cb(void *arg)
{
    (void)arg;
    if (atomic_load(&s_state) == HA_WS_AUTHENTICATING) {
        ESP_LOGW(TAG, "auth timeout (HA 没回 auth_ok)，schedule hard restart");
        /* 异步触发，避免在 esp_timer task 内直接 destroy 引发竞态 */
        esp_timer_start_once(s_hard_restart_timer, 100ULL * 1000);
    }
}

static void set_state(ha_ws_state_t s)
{
    ha_ws_state_t prev = atomic_exchange(&s_state, s);
    if (prev != s) {
        ESP_LOGI(TAG, "state: %d -> %d", prev, s);
        if (s_state_cb) s_state_cb(s, s_state_cb_user);
        /* auth 超时管理：进入 AUTHENTICATING 就开始计时；其它状态取消 */
        if (s_auth_timeout) {
            esp_timer_stop(s_auth_timeout);
            if (s == HA_WS_AUTHENTICATING) {
                esp_timer_start_once(s_auth_timeout, 30ULL * 1000 * 1000);
            }
        }
    }
}

static void send_auth(void)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "auth");
    cJSON_AddStringToObject(root, "access_token", ha_creds_token());
    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (payload) {
        int sent = esp_websocket_client_send_text(s_client, payload, strlen(payload), portMAX_DELAY);
        ESP_LOGI(TAG, "auth sent (%d bytes)", sent);
        free(payload);
    }
}

static void send_subscribe_state_changed(void)
{
    uint32_t id = atomic_fetch_add(&s_next_id, 1);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "id", id);
    cJSON_AddStringToObject(root, "type", "subscribe_events");
    cJSON_AddStringToObject(root, "event_type", "state_changed");
    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (payload) {
        int sent = esp_websocket_client_send_text(s_client, payload, strlen(payload), portMAX_DELAY);
        ESP_LOGI(TAG, "subscribe_events id=%lu sent %d bytes", (unsigned long)id, sent);
        free(payload);
    }
}

static void send_get_states(void)
{
    uint32_t id = atomic_fetch_add(&s_next_id, 1);
    s_get_states_id = id;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "id", id);
    cJSON_AddStringToObject(root, "type", "get_states");
    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (payload) {
        int sent = esp_websocket_client_send_text(s_client, payload, strlen(payload), portMAX_DELAY);
        ESP_LOGI(TAG, "get_states id=%lu sent %d bytes", (unsigned long)id, sent);
        free(payload);
    }
}

/* 处理 state_changed 事件：取出 new_state.state 推入缓存 */
static void handle_event(const cJSON *event)
{
    const cJSON *event_type = cJSON_GetObjectItem(event, "event_type");
    if (!cJSON_IsString(event_type) || strcmp(event_type->valuestring, "state_changed") != 0) return;

    const cJSON *data = cJSON_GetObjectItem(event, "data");
    if (!data) return;

    const cJSON *entity_id = cJSON_GetObjectItem(data, "entity_id");
    const cJSON *new_state = cJSON_GetObjectItem(data, "new_state");
    if (!cJSON_IsString(entity_id) || !cJSON_IsObject(new_state)) return;

    const cJSON *state = cJSON_GetObjectItem(new_state, "state");
    if (!cJSON_IsString(state)) return;

    /* 每 50 个 event 打一条流量统计（确认推送在跑） */
    static int s_event_count = 0;
    s_event_count++;
    if (s_event_count % 50 == 1) {
        ESP_LOGI(TAG, "event #%d: %s = %s", s_event_count, entity_id->valuestring, state->valuestring);
    }

    ha_state_update(entity_id->valuestring, state->valuestring);
}

/* event 快路径：完全跳过 cJSON，用 strstr 直接提取 entity_id + new_state.state。
 * HA 单条 event 可达 5-10KB，cJSON parse 几十毫秒；strstr 提取几十微秒。
 * 高速避免 WS task 抢占 LVGL CPU 时间。
 * len 参数用于判断是否做 attributes 提取（MA queue 可达 100KB+，跳过 attr 防卡）。*/
static bool fast_extract_event(const char *data, int len)
{
    const char *eid_p = strstr(data, "\"entity_id\":\"");
    if (!eid_p) return false;
    eid_p += 13;
    const char *eid_end = strchr(eid_p, '"');
    if (!eid_end || eid_end - eid_p >= 63) return false;

    /* prefix 过滤：不关心的实体直接丢，零拷贝零分配 */
    bool keep = (strncmp(eid_p, "light.",        6)  == 0
              || strncmp(eid_p, "climate.",      8)  == 0
              || strncmp(eid_p, "weather.",      8)  == 0
              || strncmp(eid_p, "sensor.ke_ting", 14) == 0
              || strncmp(eid_p, "media_player.", 13) == 0);
    if (!keep) return true;   /* 返回 true 表示这是 event，已处理（丢弃） */

    /* 从 entity_id 之后找 new_state 对象内的 state 字段 */
    const char *ns_p = strstr(eid_end, "\"new_state\":");
    if (!ns_p) return true;
    const char *st_p = strstr(ns_p, "\"state\":\"");
    if (!st_p) return true;
    st_p += 9;
    const char *st_end = strchr(st_p, '"');
    if (!st_end || st_end - st_p >= 31) return true;

    char eid_buf[64], st_buf[32];
    size_t eid_len = eid_end - eid_p;
    size_t st_len = st_end - st_p;
    memcpy(eid_buf, eid_p, eid_len); eid_buf[eid_len] = '\0';
    memcpy(st_buf, st_p, st_len);    st_buf[st_len]   = '\0';

    ha_state_update(eid_buf, st_buf);

    /* media_player.* 提取 attributes：title/artist/volume/muted 分开 set，
     * 避免某个实体（如 AVR 只有 volume，无 title）推送时把 title 清空。
     * 大消息（MA 队列含上百 KB）跳过 attribute 提取，避免多次 strstr 占满 CPU 卡 LVGL。 */
    if (strncmp(eid_buf, "media_player.", 13) == 0 && len < 8192) {
        /* title/artist/position 只从 s_metadata_entity 提取（MA 是真歌名来源）；
         * 其它 media_player.* 推送（如 AVR 自身）不提取这些字段。
         * volume/muted 不受此限制（哪个实体推都接受）。 */
        bool from_metadata = (s_metadata_entity[0] && strcmp(eid_buf, s_metadata_entity) == 0);

        if (from_metadata) {
            const char *t_p = strstr(st_end, "\"media_title\":\"");
            if (t_p) {
                t_p += 15;
                const char *t_end = strchr(t_p, '"');
                if (t_end && t_end - t_p < 64) {
                    char title[64];
                    memcpy(title, t_p, t_end - t_p);
                    title[t_end - t_p] = '\0';
                    if (title[0]) media_state_set_title(title);
                }
            }
            const char *a_p = strstr(st_end, "\"media_artist\":\"");
            if (a_p) {
                a_p += 16;
                const char *a_end = strchr(a_p, '"');
                if (a_end && a_end - a_p < 64) {
                    char artist[64];
                    memcpy(artist, a_p, a_end - a_p);
                    artist[a_end - a_p] = '\0';
                    if (artist[0]) media_state_set_artist(artist);
                }
            }
            const char *p_p = strstr(st_end, "\"media_position\":");
            if (p_p) {
                p_p += 17;
                while (*p_p == ' ') p_p++;
                media_state_set_position(strtof(p_p, NULL));
            }
            const char *d_p = strstr(st_end, "\"media_duration\":");
            if (d_p) {
                d_p += 17;
                while (*d_p == ' ') d_p++;
                media_state_set_duration(strtof(d_p, NULL));
            }
            /* entity_picture：HA 媒体代理路径，music_cover 服务负责下载 + JPEG 解码 */
            const char *ep_p = strstr(st_end, "\"entity_picture\":\"");
            if (ep_p) {
                ep_p += 18;
                const char *ep_end = strchr(ep_p, '"');
                if (ep_end && ep_end - ep_p < 255) {
                    char url[256];
                    memcpy(url, ep_p, ep_end - ep_p);
                    url[ep_end - ep_p] = '\0';
                    music_cover_set_url(url);
                }
            }
        }

        /* volume/muted 任何 media_player.* 实体推都接受 */
        const char *v_p = strstr(st_end, "\"volume_level\":");
        if (v_p) {
            v_p += 15;
            while (*v_p == ' ') v_p++;
            media_state_set_volume(strtof(v_p, NULL));
        }
        const char *m_p = strstr(st_end, "\"is_volume_muted\":");
        if (m_p) {
            m_p += 18;
            while (*m_p == ' ') m_p++;
            media_state_set_muted(strncmp(m_p, "true", 4) == 0);
        }
        /* shuffle: bool */
        const char *sh_p = strstr(st_end, "\"shuffle\":");
        if (sh_p) {
            sh_p += 10;
            while (*sh_p == ' ') sh_p++;
            media_state_set_shuffle(strncmp(sh_p, "true", 4) == 0);
        }
        /* repeat: "off" | "all" | "one" */
        const char *rp_p = strstr(st_end, "\"repeat\":\"");
        if (rp_p) {
            rp_p += 10;
            char rbuf[8] = {0};
            const char *rp_end = strchr(rp_p, '"');
            if (rp_end && rp_end - rp_p < (int)sizeof(rbuf)) {
                memcpy(rbuf, rp_p, rp_end - rp_p);
                media_state_set_repeat_str(rbuf);
            }
        }
    }
    return true;
}

/* 处理 HA 服务端推来的一条 JSON 消息 */
static void handle_message(const char *data, int len)
{
    /* event 全部走快路径（含 fast_extract_event 找不到字段时仍返回，跳过 cJSON） */
    if (strstr(data, "\"type\":\"event\"")) {
        fast_extract_event(data, len);
        return;
    }

    /* 其它消息（auth_required/auth_ok/result）走 cJSON：少且小 */
    if (len > 2048) ESP_LOGI(TAG, "handle_message: large len=%d", len);
    cJSON *root = cJSON_ParseWithLength(data, len);
    if (!root) {
        /* 大概率是 HA 推送的 state_changed event 大于 buffer_size 被分片，
         * 我们只收到第一段。第一版接受漏掉这部分超大实体；如果重要实体出现，
         * 调大 buffer_size 或加 frame 拼接。LOGD 不刷屏。 */
        ESP_LOGD(TAG, "JSON parse failed (likely fragmented, len=%d)", len);
        return;
    }

    const cJSON *type = cJSON_GetObjectItem(root, "type");
    if (!cJSON_IsString(type)) {
        cJSON_Delete(root);
        return;
    }

    if (strcmp(type->valuestring, "auth_required") == 0) {
        ESP_LOGI(TAG, "auth_required, sending token");
        set_state(HA_WS_AUTHENTICATING);
        send_auth();
    } else if (strcmp(type->valuestring, "auth_ok") == 0) {
        const cJSON *ver = cJSON_GetObjectItem(root, "ha_version");
        ESP_LOGI(TAG, "auth_ok, HA version: %s",
                 cJSON_IsString(ver) ? ver->valuestring : "?");
        set_state(HA_WS_CONNECTED);
        send_subscribe_state_changed();
        /* DISABLED: get_states 全量响应 100KB+，cJSON 同步解析让 LVGL task 卡死。
         * 已知遗留：Lights/AC 计数每次启动归零，靠 state_changed 增量累积。
         * Phase 6 改用 HTTP REST 异步拉初值或自定义 streaming JSON parser 修复。 */
    } else if (strcmp(type->valuestring, "auth_invalid") == 0) {
        const cJSON *msg = cJSON_GetObjectItem(root, "message");
        ESP_LOGE(TAG, "auth_invalid: %s",
                 cJSON_IsString(msg) ? msg->valuestring : "no msg");
        /* 不在这里断开；让 esp_websocket_client 处理 close。token 错误时重连也无济于事，
         * 但保持简单不引入特例处理。 */
    } else if (strcmp(type->valuestring, "result") == 0) {
        const cJSON *id = cJSON_GetObjectItem(root, "id");
        const cJSON *success = cJSON_GetObjectItem(root, "success");
        bool ok = cJSON_IsTrue(success);
        int id_val = cJSON_IsNumber(id) ? id->valueint : -1;
        ESP_LOGI(TAG, "result id=%d success=%d", id_val, ok);
        if (!ok) {
            const cJSON *err = cJSON_GetObjectItem(root, "error");
            if (err) {
                char *err_str = cJSON_PrintUnformatted(err);
                if (err_str) { ESP_LOGW(TAG, "  error: %s", err_str); free(err_str); }
            }
        }
        /* 是 get_states 的回复：遍历 result 数组，把每个实体的初始 state 灌入 cache */
        if (ok && id_val == (int)s_get_states_id) {
            const cJSON *arr = cJSON_GetObjectItem(root, "result");
            if (cJSON_IsArray(arr)) {
                int n = cJSON_GetArraySize(arr);
                ESP_LOGI(TAG, "get_states bootstrap: %d entities", n);
                for (int i = 0; i < n; ++i) {
                    const cJSON *e = cJSON_GetArrayItem(arr, i);
                    const cJSON *eid = cJSON_GetObjectItem(e, "entity_id");
                    const cJSON *st = cJSON_GetObjectItem(e, "state");
                    if (cJSON_IsString(eid) && cJSON_IsString(st)) {
                        ha_state_update(eid->valuestring, st->valuestring);
                    }
                }
                ESP_LOGI(TAG, "get_states bootstrap done");
            }
        }
    } else if (strcmp(type->valuestring, "event") == 0) {
        const cJSON *event = cJSON_GetObjectItem(root, "event");
        if (event) handle_event(event);
    } else {
        ESP_LOGD(TAG, "ignored msg type: %s", type->valuestring);
    }

    cJSON_Delete(root);
}

static void ws_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    esp_websocket_event_data_t *data = (esp_websocket_event_data_t *)event_data;

    switch (event_id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "WS connected");
        set_state(HA_WS_CONNECTING);   /* 等 auth_required */
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "WS disconnected");
        set_state(HA_WS_DISCONNECTED);
        break;
    case WEBSOCKET_EVENT_DATA:
        if (!s_msg_buf || data->data_len <= 0) break;
        /* 按 payload_offset / payload_len 拼接（不依赖 op_code，因为部分版本
         * 在 continuation frame 上不准确） */
        if (data->payload_offset == 0) s_msg_buf_len = 0;
        if (s_msg_buf_len + data->data_len <= MSG_BUF_CAP) {
            memcpy(s_msg_buf + s_msg_buf_len, data->data_ptr, data->data_len);
            s_msg_buf_len += data->data_len;
        } else {
            /* 太大了：超出 buffer。本帧及后续帧丢弃，直到下一次 payload_offset==0 */
            ESP_LOGW(TAG, "msg overflow: offset=%d len=%d payload_len=%d, buf=%d",
                     data->payload_offset, data->data_len, data->payload_len, s_msg_buf_len);
            s_msg_buf_len = MSG_BUF_CAP + 1;   /* 标记溢出 */
        }
        /* 完整？— offset + data_len 已达 payload_len */
        if (data->payload_offset + data->data_len >= data->payload_len) {
            if (s_msg_buf_len <= MSG_BUF_CAP) {
                /* NUL-terminate 让后续 strstr 等不至于扫整个 256KB buffer */
                if (s_msg_buf_len < MSG_BUF_CAP) {
                    s_msg_buf[s_msg_buf_len] = '\0';
                } else {
                    s_msg_buf[MSG_BUF_CAP - 1] = '\0';
                    s_msg_buf_len = MSG_BUF_CAP - 1;
                }
                handle_message((const char *)s_msg_buf, s_msg_buf_len);
            }
            s_msg_buf_len = 0;
        }
        break;
    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGE(TAG, "WS error");
        break;
    default:
        break;
    }
}

esp_err_t ha_ws_start(void)
{
    if (s_client) return ESP_OK;

    ha_state_init();
    media_state_init();

    /* 拼接缓冲：PSRAM 256KB，HA 全量 states 通常 50-200KB */
    if (!s_msg_buf) {
        s_msg_buf = heap_caps_malloc(MSG_BUF_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_msg_buf) {
            ESP_LOGE(TAG, "failed to alloc %d bytes msg buffer", MSG_BUF_CAP);
            return ESP_ERR_NO_MEM;
        }
    }

    if (!s_auth_timeout) {
        const esp_timer_create_args_t a = { .callback = auth_timeout_cb, .name = "ha_auth_to" };
        esp_timer_create(&a, &s_auth_timeout);
    }
    if (!s_hard_restart_timer) {
        const esp_timer_create_args_t a = { .callback = hard_restart_cb, .name = "ha_restart" };
        esp_timer_create(&a, &s_hard_restart_timer);
    }

    const char *ws_uri = ha_creds_ws_uri();
    if (!ws_uri || !ws_uri[0]) {
        ESP_LOGE(TAG, "HA WS URI not configured in NVS — skip start");
        return ESP_ERR_INVALID_STATE;
    }
    const esp_websocket_client_config_t cfg = {
        .uri = ws_uri,
        .reconnect_timeout_ms = 5000,
        .network_timeout_ms = 10000,
        /* HA state_changed 含整个 new_state + attributes，部分实体单条 >8KB。
         * 16KB 能覆盖绝大多数；超长仍会分片，但日志层面已足够稳定。 */
        .buffer_size = 16384,
        /* 关闭 pingpong 主动断开：实测 esp_websocket_client 的 pong 检测会误判（HA 端
         * 仍有响应），每 30~40s 触发一次 disc→reconnect→4 次状态切换，引发 UI 闪烁。
         * HA 会自身处理 zombie 连接，我们靠 socket 错误检测 + 自动重连即可。 */
        .disable_pingpong_discon = true,
    };
    s_client = esp_websocket_client_init(&cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "esp_websocket_client_init failed");
        return ESP_FAIL;
    }

    esp_err_t err = esp_websocket_register_events(s_client, WEBSOCKET_EVENT_ANY, ws_event_handler, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register_events failed: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_websocket_client_start(s_client);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "client_start failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "WS client started, connecting to %s", ws_uri);
    return ESP_OK;
}

esp_err_t ha_ws_stop(void)
{
    if (!s_client) return ESP_OK;
    ESP_LOGI(TAG, "stopping WS client (releasing TLS context)");
    esp_websocket_client_stop(s_client);
    esp_websocket_client_destroy(s_client);
    s_client = NULL;
    atomic_store(&s_state, HA_WS_DISCONNECTED);
    if (s_state_cb) s_state_cb(HA_WS_DISCONNECTED, s_state_cb_user);
    return ESP_OK;
}

esp_err_t ha_ws_call_service(const char *domain, const char *service, const char *entity_id)
{
    if (!domain || !service) return ESP_ERR_INVALID_ARG;
    if (atomic_load(&s_state) != HA_WS_CONNECTED) {
        ESP_LOGW(TAG, "call_service skipped: not connected (state=%d)", atomic_load(&s_state));
        return ESP_ERR_INVALID_STATE;
    }

    uint32_t id = atomic_fetch_add(&s_next_id, 1);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "id", id);
    cJSON_AddStringToObject(root, "type", "call_service");
    cJSON_AddStringToObject(root, "domain", domain);
    cJSON_AddStringToObject(root, "service", service);
    if (entity_id) {
        cJSON *data = cJSON_AddObjectToObject(root, "service_data");
        cJSON_AddStringToObject(data, "entity_id", entity_id);
    }

    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!payload) return ESP_ERR_NO_MEM;

    int sent = esp_websocket_client_send_text(s_client, payload, strlen(payload), pdMS_TO_TICKS(200));
    ESP_LOGI(TAG, "call_service id=%lu %s.%s %s -> sent %d bytes",
             (unsigned long)id, domain, service, entity_id ? entity_id : "(no target)", sent);
    free(payload);

    return sent < 0 ? ESP_FAIL : ESP_OK;
}

esp_err_t ha_ws_set_mute(const char *entity_id, bool muted)
{
    if (!entity_id) return ESP_ERR_INVALID_ARG;
    if (atomic_load(&s_state) != HA_WS_CONNECTED) return ESP_ERR_INVALID_STATE;

    uint32_t id = atomic_fetch_add(&s_next_id, 1);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "id", id);
    cJSON_AddStringToObject(root, "type", "call_service");
    cJSON_AddStringToObject(root, "domain", "media_player");
    cJSON_AddStringToObject(root, "service", "volume_mute");
    cJSON *data = cJSON_AddObjectToObject(root, "service_data");
    cJSON_AddStringToObject(data, "entity_id", entity_id);
    cJSON_AddBoolToObject(data, "is_volume_muted", muted);

    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!payload) return ESP_ERR_NO_MEM;
    int sent = esp_websocket_client_send_text(s_client, payload, strlen(payload), pdMS_TO_TICKS(200));
    ESP_LOGI(TAG, "volume_mute %s = %d -> %d bytes", entity_id, muted, sent);
    free(payload);
    return sent < 0 ? ESP_FAIL : ESP_OK;
}

esp_err_t ha_ws_set_volume(const char *entity_id, float level)
{
    if (!entity_id) return ESP_ERR_INVALID_ARG;
    if (atomic_load(&s_state) != HA_WS_CONNECTED) return ESP_ERR_INVALID_STATE;
    if (level < 0) level = 0;
    if (level > 1) level = 1;

    uint32_t id = atomic_fetch_add(&s_next_id, 1);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "id", id);
    cJSON_AddStringToObject(root, "type", "call_service");
    cJSON_AddStringToObject(root, "domain", "media_player");
    cJSON_AddStringToObject(root, "service", "volume_set");
    cJSON *data = cJSON_AddObjectToObject(root, "service_data");
    cJSON_AddStringToObject(data, "entity_id", entity_id);
    cJSON_AddNumberToObject(data, "volume_level", level);

    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!payload) return ESP_ERR_NO_MEM;

    int sent = esp_websocket_client_send_text(s_client, payload, strlen(payload), pdMS_TO_TICKS(200));
    ESP_LOGI(TAG, "volume_set %s = %.2f -> %d bytes", entity_id, level, sent);
    free(payload);
    return sent < 0 ? ESP_FAIL : ESP_OK;
}

esp_err_t ha_ws_set_shuffle(const char *entity_id, bool shuffle)
{
    if (!entity_id) return ESP_ERR_INVALID_ARG;
    if (atomic_load(&s_state) != HA_WS_CONNECTED) return ESP_ERR_INVALID_STATE;

    uint32_t id = atomic_fetch_add(&s_next_id, 1);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "id", id);
    cJSON_AddStringToObject(root, "type", "call_service");
    cJSON_AddStringToObject(root, "domain", "media_player");
    cJSON_AddStringToObject(root, "service", "shuffle_set");
    cJSON *data = cJSON_AddObjectToObject(root, "service_data");
    cJSON_AddStringToObject(data, "entity_id", entity_id);
    cJSON_AddBoolToObject(data, "shuffle", shuffle);

    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!payload) return ESP_ERR_NO_MEM;
    int sent = esp_websocket_client_send_text(s_client, payload, strlen(payload), pdMS_TO_TICKS(200));
    ESP_LOGI(TAG, "shuffle_set %s = %d -> %d bytes", entity_id, shuffle, sent);
    free(payload);
    return sent < 0 ? ESP_FAIL : ESP_OK;
}

esp_err_t ha_ws_set_repeat(const char *entity_id, const char *mode)
{
    if (!entity_id || !mode) return ESP_ERR_INVALID_ARG;
    if (atomic_load(&s_state) != HA_WS_CONNECTED) return ESP_ERR_INVALID_STATE;

    uint32_t id = atomic_fetch_add(&s_next_id, 1);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "id", id);
    cJSON_AddStringToObject(root, "type", "call_service");
    cJSON_AddStringToObject(root, "domain", "media_player");
    cJSON_AddStringToObject(root, "service", "repeat_set");
    cJSON *data = cJSON_AddObjectToObject(root, "service_data");
    cJSON_AddStringToObject(data, "entity_id", entity_id);
    cJSON_AddStringToObject(data, "repeat", mode);

    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!payload) return ESP_ERR_NO_MEM;
    int sent = esp_websocket_client_send_text(s_client, payload, strlen(payload), pdMS_TO_TICKS(200));
    ESP_LOGI(TAG, "repeat_set %s = %s -> %d bytes", entity_id, mode, sent);
    free(payload);
    return sent < 0 ? ESP_FAIL : ESP_OK;
}

ha_ws_state_t ha_ws_get_state(void)
{
    return atomic_load(&s_state);
}

void ha_ws_register_state_cb(ha_ws_state_cb_t cb, void *user_data)
{
    s_state_cb = cb;
    s_state_cb_user = user_data;
}
