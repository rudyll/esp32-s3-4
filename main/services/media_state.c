/*
 * media_state.c
 */

#include "media_state.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

#define TITLE_MAX   64
#define ARTIST_MAX  64

static char s_title[TITLE_MAX] = "";
static char s_artist[ARTIST_MAX] = "";
static float s_volume = -1.0f;     /* -1 = 未知 */
static bool s_muted = false;
static float s_position = -1.0f;   /* HA 推送的原始位置（秒） */
static float s_duration = -1.0f;
static int64_t s_position_ts_us = 0;   /* 收到 position 时本地时间戳 */
static bool s_shuffle = false;
static media_repeat_t s_repeat = MEDIA_REPEAT_OFF;
static SemaphoreHandle_t s_mutex = NULL;

esp_err_t media_state_init(void)
{
    if (s_mutex) return ESP_OK;
    s_mutex = xSemaphoreCreateMutex();
    return s_mutex ? ESP_OK : ESP_ERR_NO_MEM;
}

void media_state_set_title(const char *title)
{
    if (!s_mutex || !title) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    strncpy(s_title, title, TITLE_MAX - 1);
    s_title[TITLE_MAX - 1] = '\0';
    xSemaphoreGive(s_mutex);
}

void media_state_set_artist(const char *artist)
{
    if (!s_mutex || !artist) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    strncpy(s_artist, artist, ARTIST_MAX - 1);
    s_artist[ARTIST_MAX - 1] = '\0';
    xSemaphoreGive(s_mutex);
}

void media_state_get(const char **title_out, const char **artist_out)
{
    if (title_out)  *title_out  = s_title;
    if (artist_out) *artist_out = s_artist;
}

void media_state_set_volume(float v)
{
    if (v < 0) v = -1.0f;
    else if (v > 1) v = 1.0f;
    s_volume = v;
}

float media_state_get_volume(void)
{
    return s_volume;
}

void media_state_set_muted(bool m) { s_muted = m; }
bool media_state_get_muted(void)   { return s_muted; }

void media_state_set_position(float pos)
{
    s_position = pos;
    s_position_ts_us = esp_timer_get_time();
}

void media_state_set_duration(float dur) { s_duration = dur; }
float media_state_get_duration(void)     { return s_duration; }

float media_state_get_position(bool playing)
{
    if (s_position < 0) return -1.0f;
    if (!playing) return s_position;
    float elapsed = (esp_timer_get_time() - s_position_ts_us) / 1e6f;
    float p = s_position + elapsed;
    if (s_duration > 0 && p > s_duration) p = s_duration;
    return p;
}

void media_state_set_shuffle(bool s) { s_shuffle = s; }
bool media_state_get_shuffle(void)   { return s_shuffle; }

void media_state_set_repeat_str(const char *s)
{
    if (!s) return;
    if      (strcmp(s, "all") == 0) s_repeat = MEDIA_REPEAT_ALL;
    else if (strcmp(s, "one") == 0) s_repeat = MEDIA_REPEAT_ONE;
    else                            s_repeat = MEDIA_REPEAT_OFF;
}
media_repeat_t media_state_get_repeat(void) { return s_repeat; }

const char *media_state_repeat_to_str(media_repeat_t r)
{
    switch (r) {
    case MEDIA_REPEAT_ALL: return "all";
    case MEDIA_REPEAT_ONE: return "one";
    default:               return "off";
    }
}
