/*
 * boot_orchestrator.h — 慢启动调度器
 *
 * 把"WiFi 连接 + SNTP + HTTP bootstrap + WS"拆开按时间表启动，
 * 避免冷启动时所有任务同时挤在 CPU 上和 LVGL 抢资源导致白屏/卡死。
 *
 * 时间表（从 main 调用 boot_orchestrator_start 起算）：
 *   T=15s  wifi_manager_init  (含连接握手 + DHCP)
 *   T=30s  time_sync_start    (SNTP)
 *   T=45s  bootstrap_start    (HTTP GET /api/states)
 *   T=60s  ha_ws_start        (WS 连接 + auth + subscribe)
 *
 * 任何一步失败（特别是 WiFi 没连上），后续步骤跳过。
 * 只在 main 检测到有 WiFi 凭证（wifi_manager_has_credentials）时调用——
 * 没凭证时直接进入配网（同步），不走 orchestrator。
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void boot_orchestrator_start(void);

#ifdef __cplusplus
}
#endif
