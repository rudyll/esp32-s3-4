/*
 * page_wifi_setup.h — 配网引导页
 *
 * 全屏：显示「连接到 SmartDoor-XXXX，浏览器开 http://192.168.4.1」
 * 配网完成后这个屏幕会被销毁，进入主 UI。
 */

#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 创建（接管整个屏幕）。必须在 LVGL lock 内调用。 */
void page_wifi_setup_create(const char *ap_ssid);

#ifdef __cplusplus
}
#endif
