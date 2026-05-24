/*
 * page_door.h — 独立门锁页（单击即开门）
 *
 * 因为用户主动切到此页 = 表意已明确，所以无需长按。
 * 单击大圆按钮即触发 door_open()。
 * 与顶栏长按区互补（其他页面也能开门）。
 */

#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void page_door_create(lv_obj_t *parent);

#ifdef __cplusplus
}
#endif
