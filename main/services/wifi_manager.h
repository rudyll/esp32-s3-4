/*
 * wifi_manager.h — Wi-Fi 主状态机
 *
 * 启动逻辑：
 *   1. NVS 读 saved_ssid / saved_password
 *   2. 有 → STA 模式连接，连上后 wifi_manager_is_connected() = true
 *   3. 无 / 连接失败 3 次 → 切到配网模式（provisioning_start）
 *
 * 配网完成（接收到新凭证）会调 wifi_manager_save_credentials，
 * 然后整机 esp_restart 进入 STA 模式。
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 初始化 + 启动（非阻塞，返回后状态机在后台跑） */
esp_err_t wifi_manager_init(void);

/* 快查：NVS 里是否已有保存的 WiFi 凭证。不初始化 wifi 栈，仅读 NVS。
 * 慢启动用：main 先用这个决定 UI（page_home vs page_wifi_setup），
 * wifi_manager_init 延后到 orchestrator T=15s 才跑。 */
bool wifi_manager_has_credentials(void);

/* 当前是否成功连上家用 Wi-Fi */
bool wifi_manager_is_connected(void);

/* 当前是否处于配网（AP）模式 */
bool wifi_manager_is_provisioning(void);

/* 保存凭证到 NVS（provisioning 模块收到表单后调用） */
esp_err_t wifi_manager_save_credentials(const char *ssid, const char *password);

/* 获取 AP 模式下生成的 SSID，例如 "SmartDoor-A1B2" */
const char *wifi_manager_get_ap_ssid(void);

#ifdef __cplusplus
}
#endif
