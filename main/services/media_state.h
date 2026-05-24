/*
 * media_state.h — 当前播放元数据（title / artist）
 *
 * ha_state 只缓存 state 字符串，media_title / media_artist 在 attributes 里。
 * ha_ws_client 解析 media_player.* event 时调 media_state_set。
 * page_music timer 拉 media_state_get 显示。
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t media_state_init(void);
/* 分开 set 避免一个实体推送时清掉另一个实体提供的字段 */
void media_state_set_title(const char *title);
void media_state_set_artist(const char *artist);
/* 注意：返回的指针下次 set 时会被覆盖；调用方应即时使用，不要长期持有。 */
void media_state_get(const char **title_out, const char **artist_out);

/* 音量 0..1；-1 表示尚未收到 */
void media_state_set_volume(float v);
float media_state_get_volume(void);

/* 静音 */
void media_state_set_muted(bool m);
bool media_state_get_muted(void);

/* Shuffle / Repeat。repeat 是 HA 的字符串枚举 "off"/"all"/"one"。 */
typedef enum {
    MEDIA_REPEAT_OFF = 0,
    MEDIA_REPEAT_ALL,
    MEDIA_REPEAT_ONE,
} media_repeat_t;

void media_state_set_shuffle(bool s);
bool media_state_get_shuffle(void);
void media_state_set_repeat_str(const char *s);   /* "off"/"all"/"one" */
media_repeat_t media_state_get_repeat(void);
const char *media_state_repeat_to_str(media_repeat_t r);

/* 播放进度（秒）。media_state 内部记本地时间戳，UI 可据此推算实时位置。
 * 总时长 -1 表示未知。 */
void media_state_set_position(float pos_sec);
void media_state_set_duration(float dur_sec);
float media_state_get_duration(void);
/* 实时位置：playing=true 时按本地时间累加；false 时返回最后一次 set 的原始值 */
float media_state_get_position(bool playing);

#ifdef __cplusplus
}
#endif
