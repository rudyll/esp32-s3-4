/*
 * page_door.c — 独立门锁页
 *
 * 居中大圆按钮 220×220，单击即开门。
 * 锁图标用 lv_arc（上半圆锁环）+ lv_obj（圆角矩形锁体）拼装，
 * 因为 LVGL 9 内置 symbol 集没有 lock/door。
 */

#include "page_door.h"
#include "ui_theme.h"
#include "door_control.h"
#include "esp_log.h"

static const char *TAG = "page_door";

#define BTN_SIZE            220
#define LOCK_BODY_W         64
#define LOCK_BODY_H         54
#define LOCK_SHACKLE_D      40       /* 锁环直径 */
#define LOCK_SHACKLE_THICK  6        /* 锁环线宽 */
#define LOCK_BODY_RADIUS    8
#define FEEDBACK_MS         1500

static lv_obj_t *s_btn = NULL;
static lv_obj_t *s_lock_body = NULL;
static lv_obj_t *s_lock_shackle = NULL;
static lv_obj_t *s_keyhole = NULL;
static lv_obj_t *s_hint = NULL;

static void apply_lock_color(lv_color_t c)
{
    lv_obj_set_style_bg_color(s_lock_body, c, 0);
    lv_obj_set_style_arc_color(s_lock_shackle, c, LV_PART_MAIN);
}

static void reset_feedback_timer_cb(lv_timer_t *t)
{
    lv_obj_set_style_bg_color(s_btn, ui_theme_color_card(), 0);
    apply_lock_color(ui_theme_color_text());
    lv_obj_set_style_bg_color(s_keyhole, ui_theme_color_card(), 0);
    lv_label_set_text(s_hint, "开门");
    lv_obj_set_style_text_color(s_hint, ui_theme_color_text_sub(), 0);
    lv_timer_delete(t);
}

static void on_clicked(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "Click -> door_open()");

    /* 反馈：按钮变绿 + 锁图标变白 + 提示文字变白 */
    lv_obj_set_style_bg_color(s_btn, COLOR_OLIVE, 0);
    apply_lock_color(lv_color_hex(0xFFFFFF));
    lv_obj_set_style_bg_color(s_keyhole, COLOR_OLIVE, 0);
    lv_label_set_text(s_hint, "已开");
    lv_obj_set_style_text_color(s_hint, lv_color_hex(0xFFFFFF), 0);

    door_open();

    lv_timer_t *t = lv_timer_create(reset_feedback_timer_cb, FEEDBACK_MS, NULL);
    lv_timer_set_repeat_count(t, 1);
}

void page_door_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, ui_theme_color_bg(), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    /* 大圆按钮 */
    s_btn = lv_obj_create(parent);
    lv_obj_remove_style_all(s_btn);
    lv_obj_set_size(s_btn, BTN_SIZE, BTN_SIZE);
    lv_obj_center(s_btn);
    lv_obj_set_style_radius(s_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_btn, ui_theme_color_card(), 0);
    lv_obj_set_style_bg_opa(s_btn, LV_OPA_COVER, 0);
    /* iOS lock-screen 风柔阴影。LCD 已开双 framebuffer（CONFIG_BSP_LCD_RGB_BUFFER_NUMS=2），
     * tab swipe 不会撕裂；之前单 buffer 时砍掉的阴影现在恢复。 */
    lv_obj_set_style_shadow_color(s_btn, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(s_btn, LV_OPA_20, 0);
    lv_obj_set_style_shadow_width(s_btn, 24, 0);
    lv_obj_set_style_shadow_offset_y(s_btn, 6, 0);
    lv_obj_set_style_shadow_spread(s_btn, 0, 0);
    lv_obj_set_style_border_width(s_btn, 0, 0);
    lv_obj_add_flag(s_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scrollbar_mode(s_btn, LV_SCROLLBAR_MODE_OFF);

    /* 锁体（圆角矩形，居中略偏下） */
    s_lock_body = lv_obj_create(s_btn);
    lv_obj_remove_style_all(s_lock_body);
    lv_obj_set_size(s_lock_body, LOCK_BODY_W, LOCK_BODY_H);
    lv_obj_align(s_lock_body, LV_ALIGN_CENTER, 0, -2);
    lv_obj_set_style_radius(s_lock_body, LOCK_BODY_RADIUS, 0);
    lv_obj_set_style_bg_color(s_lock_body, ui_theme_color_text(), 0);
    lv_obj_set_style_bg_opa(s_lock_body, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_lock_body, 0, 0);
    lv_obj_remove_flag(s_lock_body, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scrollbar_mode(s_lock_body, LV_SCROLLBAR_MODE_OFF);

    /* 锁环（上半圆 arc，骑在锁体顶部） */
    s_lock_shackle = lv_arc_create(s_btn);
    lv_obj_set_size(s_lock_shackle, LOCK_SHACKLE_D, LOCK_SHACKLE_D);
    lv_obj_align_to(s_lock_shackle, s_lock_body, LV_ALIGN_OUT_TOP_MID, 0, LOCK_SHACKLE_THICK);
    lv_arc_set_bg_angles(s_lock_shackle, 180, 360);     /* 上半圆 */
    lv_arc_set_value(s_lock_shackle, 0);
    lv_obj_remove_style(s_lock_shackle, NULL, LV_PART_KNOB);
    lv_obj_set_style_arc_width(s_lock_shackle, LOCK_SHACKLE_THICK, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_lock_shackle, 0, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_lock_shackle, ui_theme_color_text(), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_lock_shackle, true, LV_PART_MAIN);
    lv_obj_remove_flag(s_lock_shackle, LV_OBJ_FLAG_CLICKABLE);

    /* 锁孔（小圆点，让锁更像锁） */
    s_keyhole = lv_obj_create(s_lock_body);
    lv_obj_remove_style_all(s_keyhole);
    lv_obj_set_size(s_keyhole, 10, 10);
    lv_obj_center(s_keyhole);
    lv_obj_set_style_radius(s_keyhole, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_keyhole, ui_theme_color_card(), 0);
    lv_obj_set_style_bg_opa(s_keyhole, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_keyhole, 0, 0);
    lv_obj_remove_flag(s_keyhole, LV_OBJ_FLAG_CLICKABLE);

    /* 提示文字 */
    s_hint = lv_label_create(s_btn);
    lv_label_set_text(s_hint, "开门");
    lv_obj_set_style_text_font(s_hint, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(s_hint, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(s_hint, ui_theme_color_text_sub(), 0);
    lv_obj_align(s_hint, LV_ALIGN_CENTER, 0, 60);
    lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_add_event_cb(s_btn, on_clicked, LV_EVENT_CLICKED, NULL);

    ESP_LOGI(TAG, "Door page created (centered %dx%d button)", BTN_SIZE, BTN_SIZE);
}
