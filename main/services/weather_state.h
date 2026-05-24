/*
 * weather_state.h — 室外天气元数据（temperature 在 attributes 内）
 *
 * 类似 media_state：ha_state 只缓存 state 字符串，attributes 需要专门提取。
 * weather entity 的 state 是天气描述（sunny/cloudy/...），temperature 是数字 attribute。
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* -1000 = 未知 */
void weather_state_set_temp(float t_celsius);
float weather_state_get_temp(void);

#ifdef __cplusplus
}
#endif
