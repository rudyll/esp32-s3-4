/*
 * door_control.h — 开门控制服务
 *
 * 职责：
 *   - 初始化 XL9535 继电器
 *   - 提供 door_open() 给 UI 调用
 *   - 继电器吸合脉宽控制（默认 500ms）
 *
 * 容错：若 XL9535 不在线（继电器未接），init 会返回错误但不阻塞启动。
 *       door_open() 在硬件未就绪时只记日志，不崩溃。
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 初始化（main 启动时调一次） */
esp_err_t door_control_init(void);

/* 当前硬件是否在线 */
bool door_control_is_ready(void);

/* 触发开门（吸合继电器 ~500ms 后释放） */
esp_err_t door_open(void);

#ifdef __cplusplus
}
#endif
