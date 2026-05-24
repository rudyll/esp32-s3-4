/*
 * page_home.h — 主页（时钟 / 天气 / 室温 / 灯光状态）
 *
 * Phase 1.1: 仅占位，显示页面标题。
 */

#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 把主页内容创建到给定父容器中 */
void page_home_create(lv_obj_t *parent);

#ifdef __cplusplus
}
#endif
