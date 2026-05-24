/*
 * ota.h — Over-The-Air 固件升级
 *
 * 触发方式：
 *   A. HA WS：监听 input_text.door_panel_ota_url 实体，state 变成 URL 时触发
 *   B. 设备：Door 页长按 5 秒 → 弹"更新固件"确认 → 拉 GitHub Releases latest
 *
 * 安全：
 *   - HTTPS 强制（GitHub 必然 https，mbedtls 证书 bundle 已开）
 *   - bootloader rollback：新版启动后若 ota_mark_app_valid 没调用，自动切回旧版
 *   - 分区表双 OTA 槽（partitions.csv），新版烧不破坏运行版
 *
 * 启动时 ota_init() 标记当前 app 为已验证，关闭 rollback 计时。
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* GitHub Releases latest 别名（302 重定向到具体 tag） */
#define OTA_LATEST_URL  "https://github.com/rudyll/esp32-s3-4/releases/latest/download/smart_door_panel.bin"

typedef enum {
    OTA_STATE_IDLE = 0,
    OTA_STATE_CONNECTING,
    OTA_STATE_DOWNLOADING,
    OTA_STATE_VERIFYING,
    OTA_STATE_REBOOTING,
    OTA_STATE_ERROR,
} ota_state_t;

/* 启动调用：标记 app 验证通过，取消 rollback 计时。
 * 不调的话第一次 OTA 后会自动回滚到老版。 */
void ota_init(void);

/* 启动升级。url 为 https:// 完整地址。task 异步进行，立刻返回。 */
esp_err_t ota_start(const char *url);

/* 查询当前状态（UI 显示进度用） */
ota_state_t ota_get_state(void);
int         ota_get_progress(void);   /* 0-100 */
const char *ota_get_message(void);    /* 错误时给人看的字符串 */

#ifdef __cplusplus
}
#endif
