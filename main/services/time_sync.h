/*
 * time_sync.h — SNTP 时间同步
 *
 * 在 Wi-Fi 连上后调用 time_sync_start()。
 * 同步成功后 time() / localtime_r() 返回 CST (UTC+8) 本地时间。
 * 第一次同步通常需要 1-3 秒；UI 在 tm_year < 100 时显示占位。
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void time_sync_start(void);

#ifdef __cplusplus
}
#endif
