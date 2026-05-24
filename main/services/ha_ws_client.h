/*
 * ha_ws_client.h — Home Assistant WebSocket 客户端
 *
 * 职责：
 *   - 维护到 HA 的 WS 长连接（带自动重连）
 *   - 完成 auth handshake (auth_required → auth → auth_ok)
 *   - 提供 call_service 接口给 UI 触发 HA 场景/灯/脚本
 *   - 暴露连接状态变化回调给 UI 用（顶栏在线状态图标）
 *
 * 第一版（Phase 2.1+2.2）：连接 + auth + call_service
 * 后续：subscribe_events + state 缓存 (Phase 2.3)
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HA_WS_DISCONNECTED = 0,
    HA_WS_CONNECTING,
    HA_WS_AUTHENTICATING,
    HA_WS_CONNECTED,
} ha_ws_state_t;

typedef void (*ha_ws_state_cb_t)(ha_ws_state_t state, void *user_data);

/* 启动 WS 客户端（必须在 wifi 已连上后调用，内部自带重连） */
esp_err_t ha_ws_start(void);

/* 停掉 WS 客户端并释放 TLS 上下文（OTA 等需要大块 internal heap 的场景前调）。
 * 调用后状态会变成 HA_WS_DISCONNECTED，需要 ha_ws_start() 才能恢复。 */
esp_err_t ha_ws_stop(void);

/* 调用 HA service：
 *   ha_ws_call_service("light", "turn_off", "light.deng_guang")
 *   ha_ws_call_service("scene", "turn_on", "scene.ke_ting_hui_jia_mo_shi")
 *   ha_ws_call_service("script", "turn_on", "script.close_all_ac")
 * entity_id 可为 NULL（针对无 target 的 service） */
esp_err_t ha_ws_call_service(const char *domain, const char *service, const char *entity_id);

/* 设置 media_player 音量：level 0..1 */
esp_err_t ha_ws_set_volume(const char *entity_id, float level);

/* 切换 media_player 静音 */
esp_err_t ha_ws_set_mute(const char *entity_id, bool muted);

/* media_player.shuffle_set */
esp_err_t ha_ws_set_shuffle(const char *entity_id, bool shuffle);

/* media_player.repeat_set，mode: "off" | "all" | "one" */
esp_err_t ha_ws_set_repeat(const char *entity_id, const char *mode);

/* 指定哪个实体的事件提供 title/artist/position/duration（其它 media_player.* 实体的
 * 这些字段会被忽略，避免 AVR 自身的 media_title 覆盖 MA 提供的真歌名） */
void ha_ws_set_metadata_entity(const char *entity_id);

/* 当前连接状态 */
ha_ws_state_t ha_ws_get_state(void);

/* 注册状态变化回调（同一时刻只允许一个回调，覆盖式）。 */
void ha_ws_register_state_cb(ha_ws_state_cb_t cb, void *user_data);

#ifdef __cplusplus
}
#endif
