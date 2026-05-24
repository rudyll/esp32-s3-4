/*
 * idle_screen.h — 三阶段息屏
 *
 * 用户无操作（无触摸）：
 *   30s → 亮度降到 50%（"呼吸态"占位，第一版静态降低）
 *   60s → 亮度降到 15%
 *   120s → 关背光
 * 触摸 → 立即恢复 100%
 *
 * 实现：LVGL timer 每 3 秒检查 lv_display_get_inactive_time。
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void idle_screen_start(void);

#ifdef __cplusplus
}
#endif
