/*
 * ha_state.h — HA 实体状态缓存
 *
 * UI 注册"感兴趣的实体"，ha_ws_client 收到 state_changed 推送时更新这里。
 *
 * 注册：ha_state_watch("sensor.ke_ting_wen_du", on_temp_changed, NULL);
 * 查询：const char *s = ha_state_get("sensor.ke_ting_wen_du");  // "23.5"
 *
 * 回调线程：WS 事件线程，调用 LVGL API 前需要 lvgl_port_lock()。
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*ha_state_changed_cb_t)(const char *entity_id, const char *new_state, void *user);

esp_err_t ha_state_init(void);

/* 注册感兴趣的实体。cb 可为 NULL（只缓存不回调）。
 * 同一 entity_id 重复注册会覆盖回调。 */
void ha_state_watch(const char *entity_id, ha_state_changed_cb_t cb, void *user);

/* ha_ws_client 收到 state_changed 时调用。未 watch 的实体会被静默丢弃。 */
void ha_state_update(const char *entity_id, const char *new_state);

/* 获取当前缓存值。返回内部指针，下次更新会变，不要 free / 长期持有。
 * 实体未 watch 或未收到推送时返回 NULL。 */
const char *ha_state_get(const char *entity_id);

/* 前缀 watch：所有以 prefix 开头的 entity_id state 变化都会调 cb。
 * 用于统计类场景（开着的灯数、开着的空调数），不需要为每个实体单独 watch。
 * 注意：prefix watch 不缓存 state；cb 内部需自行维护必要状态。
 * 触发条件：每次收到 state_changed（包括无变化）都触发，cb 自行判重。 */
void ha_state_watch_prefix(const char *prefix, ha_state_changed_cb_t cb, void *user);

#ifdef __cplusplus
}
#endif
