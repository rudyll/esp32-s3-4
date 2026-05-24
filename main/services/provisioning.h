/*
 * provisioning.h — 配网模式（SoftAP + HTTP）
 *
 * 启动 AP + HTTP 服务器，让用户用手机浏览器配置 Wi-Fi。
 * 流程：
 *   1. AP "SmartDoor-XXXX" 开启（开放，无密码）
 *   2. ESP IP = 192.168.4.1
 *   3. 用户连 AP → 浏览器开 http://192.168.4.1
 *   4. POST /save 含 ssid+password → 存 NVS → esp_restart
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t provisioning_start(void);

#ifdef __cplusplus
}
#endif
