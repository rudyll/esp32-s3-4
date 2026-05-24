/*
 * idle_screen.c
 */

#include "idle_screen.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"
#include "esp_log.h"

static const char *TAG = "idle";

#define DIM1_MS    30000UL    /* 30s → 50% */
#define DIM2_MS    60000UL    /* 60s → 15% */
#define OFF_MS    120000UL    /* 120s → 关 */

#define BRIGHT_FULL  100
#define BRIGHT_DIM1  50
#define BRIGHT_DIM2  15
#define BRIGHT_OFF   0

static int s_stage = -1;   /* 强制首次 set */

static int stage_for(uint32_t idle_ms)
{
    if (idle_ms < DIM1_MS) return 0;
    if (idle_ms < DIM2_MS) return 1;
    if (idle_ms < OFF_MS)  return 2;
    return 3;
}

static int brightness_for(int stage)
{
    switch (stage) {
    case 0: return BRIGHT_FULL;
    case 1: return BRIGHT_DIM1;
    case 2: return BRIGHT_DIM2;
    case 3: return BRIGHT_OFF;
    default: return BRIGHT_FULL;
    }
}

static void idle_check_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t idle_ms = lv_display_get_inactive_time(NULL);
    int stage = stage_for(idle_ms);
    if (stage != s_stage) {
        int b = brightness_for(stage);
        bsp_display_brightness_set(b);
        ESP_LOGI(TAG, "stage %d (idle %lums) -> brightness %d%%", stage, (unsigned long)idle_ms, b);
        s_stage = stage;
    }
}

void idle_screen_start(void)
{
    bsp_display_lock(0);
    /* 每 3 秒检查（足以及时响应阶段切换；CPU 开销可忽略） */
    lv_timer_create(idle_check_cb, 3000, NULL);
    bsp_display_unlock();
    ESP_LOGI(TAG, "Idle screen armed (30s→50%%, 60s→15%%, 120s→off)");
}
