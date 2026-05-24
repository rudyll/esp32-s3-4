/*
 * bootstrap.h — HA 全量状态初值化
 *
 * 启动后用 HTTP REST 拉 /api/states 全量，cJSON 解析在 CPU 1 独立 task 跑，
 * 不影响 CPU 0 的 LVGL 渲染。解决"每次重启 Lights/AC 计数归零"的问题。
 *
 * 为什么不用 WS get_states：WS 全量 result 同步在 WS task（CPU 0）cJSON parse
 * 占用 >10s CPU，让 LVGL 死锁触发 watchdog。
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* 在 wifi 连上 + ha_ws 启动后调用。内部启动一个 CPU 1 task。 */
void bootstrap_start(void);

#ifdef __cplusplus
}
#endif
