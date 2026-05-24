/*
 * watchdog.h — LVGL task 卡死自愈
 *
 * LVGL task 在 page poll 时调 watchdog_kick()。
 * 独立 task 在 CPU 1 监控心跳：若连续 N 秒没更新视为卡死，触发 esp_restart()。
 *
 * 设计动机：装墙后断电不便；卡死时系统自动重启 ~5 秒后恢复，比永久卡死强。
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void watchdog_start(void);
void watchdog_kick(void);

#ifdef __cplusplus
}
#endif
