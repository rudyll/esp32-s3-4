/*
 * ui_main.h — UI 顶层管理器
 *
 * 负责创建主屏：tabview + 三页 + 底部导航。
 * Phase 1.3 后会加全局开门按钮。
 *
 * 调用约定：必须在 bsp_display_lock() 内调用。
 */

#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 初始化主 UI（在持有 LVGL 锁的上下文中调用） */
void ui_main_init(void);

#ifdef __cplusplus
}
#endif
