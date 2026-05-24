/*
 * ha_creds.h — Home Assistant 凭证（运行时 NVS 存储）
 *
 * 设计目标：让固件 .bin 不含任何 HA token / IP，可以安全公开发布到 GitHub。
 * 凭证在首次配网时由用户在 AP 配置页输入，存进 NVS，OTA 不丢。
 *
 * 启动顺序：
 *   1. main.c 先调 ha_creds_init() 从 NVS 装载
 *   2. ha_creds_is_configured() 检查是否齐全
 *   3. 不全 → 进 provisioning（即使 WiFi 已有也得重新配，因为 HA 信息缺失）
 *   4. 齐全 → 正常启动
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HA_URL_MAX     96
#define HA_TOKEN_MAX   260
#define ADMIN_PWD_MAX  64

/* 启动时调一次，从 NVS 装载到内存 */
esp_err_t ha_creds_init(void);

/* token + URL 都不空才算齐全 */
bool ha_creds_is_configured(void);

/* HA HTTP base URL，例如 "http://192.168.1.100:8123"（无尾斜杠）。
 * 未配置则返回 "" 空串。 */
const char *ha_creds_http_base(void);

/* HA WebSocket URI，从 http/https 自动派生 ws/wss + /api/websocket。
 * 未配置则返回 ""。 */
const char *ha_creds_ws_uri(void);

/* HA 长期访问令牌。未配置返回 ""。 */
const char *ha_creds_token(void);

/* provisioning 收到表单后调，保存到 NVS。重启后 ha_creds_init 会重新读到。 */
esp_err_t ha_creds_save(const char *url, const char *token);

/* 测试 / 重置用：清空 NVS 里的 HA 凭证 */
esp_err_t ha_creds_erase(void);

/* Web 管理后台密码（HTTP Basic Auth，username 固定为 admin）。
 * 空 = 未设置（web 后台进入 "需设置密码" 模式）。 */
const char *admin_password_get(void);
esp_err_t admin_password_set(const char *pwd);

#ifdef __cplusplus
}
#endif
