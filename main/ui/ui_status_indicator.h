/*
 * ui_status_indicator.h — 顶部 HA 在线状态小圆点
 *
 * 右上角 12px 圆点：
 *   绿 = HA WS 已连接
 *   驼 = 正在连接 / authenticating
 *   红 = 断开
 *
 * 注册到 ha_ws_register_state_cb，状态变化时改颜色。
 * 调用约定：在 ui_main_init() 之后调用，必须在 LVGL lock 内。
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void ui_status_indicator_create(void);

#ifdef __cplusplus
}
#endif
