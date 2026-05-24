/*
 * ui_status_indicator.c
 *
 * 顶部右上角小圆点。颜色随 HA WS 状态变化。
 *
 * 实现：LVGL timer 每 500ms 在 LVGL 线程内拉 ha_ws_get_state() + 改色。
 * 不在 WS 线程跨线程调 LVGL（之前那种实现在 WS 反复重连时引起 lock 风暴）。
 */

#include "ui_status_indicator.h"
#include "ui_theme.h"
#include "../services/ha_ws_client.h"
#include "lvgl.h"
#include "esp_log.h"

static const char *TAG = "status_ind";

#define DOT_SIZE        16
#define DOT_MARGIN      8

static lv_obj_t *s_dot = NULL;
static ha_ws_state_t s_last_state = (ha_ws_state_t)-1;

static lv_color_t color_for_state(ha_ws_state_t s)
{
    switch (s) {
    case HA_WS_CONNECTED:        return lv_color_hex(0x4CAF50);  /* Material Green */
    case HA_WS_AUTHENTICATING:
    case HA_WS_CONNECTING:       return lv_color_hex(0xFFC107);  /* Material Amber */
    case HA_WS_DISCONNECTED:
    default:                     return lv_color_hex(0xF44336);  /* Material Red */
    }
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_dot) return;
    ha_ws_state_t s = ha_ws_get_state();
    if (s != s_last_state) {
        lv_obj_set_style_bg_color(s_dot, color_for_state(s), 0);
        s_last_state = s;
        ESP_LOGI(TAG, "ws state -> %d", (int)s);
    }
}

void ui_status_indicator_create(void)
{
    lv_obj_t *scr = lv_screen_active();

    s_dot = lv_obj_create(scr);
    lv_obj_remove_style_all(s_dot);
    lv_obj_set_size(s_dot, DOT_SIZE, DOT_SIZE);
    lv_obj_align(s_dot, LV_ALIGN_TOP_RIGHT, -DOT_MARGIN, DOT_MARGIN);
    lv_obj_set_style_radius(s_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_dot, color_for_state(ha_ws_get_state()), 0);
    lv_obj_set_style_bg_opa(s_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_dot, 0, 0);
    lv_obj_remove_flag(s_dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(s_dot);

    lv_timer_create(poll_cb, 500, NULL);

    ESP_LOGI(TAG, "Status indicator created (timer-polled)");
}
