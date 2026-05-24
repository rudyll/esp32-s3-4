/*
 * web_admin.h — 设备 LAN HTTP 管理后台
 *
 * WiFi 连接成功后启动 HTTP server，监听 80 端口。
 * 浏览器访问 http://<device-ip>/ 或 http://smartdoor.local/。
 *
 * 路由：
 *   GET  /            首页 HTML（含状态卡片 + 按钮）
 *   GET  /api/status  JSON 状态（版本、uptime、RSSI、heap）
 *   POST /api/ota     触发 OTA（body 可选 url，缺省 GitHub latest）
 *   GET  /api/ota     OTA 状态轮询
 *   POST /api/restart 重启
 *   POST /api/factory_reset 清 NVS + 重启 → 强制 AP 配网
 *   POST /api/ha      改 HA URL/token（form: url, token）
 *   POST /api/wifi    改 WiFi（form: ssid, password）→ 不擦 HA
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t web_admin_start(void);   /* WiFi 已连后调用 */
esp_err_t web_admin_stop(void);

#ifdef __cplusplus
}
#endif
