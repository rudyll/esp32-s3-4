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
#include "../services/ota.h"
#include "esp_log.h"

static const char *TAG = "page_door";

#define BTN_SIZE            220
#define LOCK_BODY_W         64
#define LOCK_BODY_H         54
#define LOCK_SHACKLE_D      40       /* 锁环直径 */
#define LOCK_SHACKLE_THICK  6        /* 锁环线宽 */
#define LOCK_BODY_RADIUS    8
#define FEEDBACK_MS         1500
#define OTA_LONG_PRESS_SEC  5    /* 长按多少秒触发 OTA */

static lv_obj_t *s_btn = NULL;
static lv_obj_t *s_lock_body = NULL;
static lv_obj_t *s_lock_shackle = NULL;
static lv_obj_t *s_ota_overlay = NULL;
static lv_obj_t *s_ota_progress_bar = NULL;
static lv_obj_t *s_ota_progress_lbl = NULL;
static lv_obj_t *s_ota_status_lbl   = NULL;
static lv_timer_t *s_longpress_timer = NULL;
static int s_press_secs = 0;
static lv_obj_t *s_longpress_hint = NULL;  /* 按住时显示在屏幕中央的倒计时 */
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

/* ---------- OTA overlay：长按触发后显示进度 ---------- */

static const char *ota_state_text(ota_state_t s)
{
    switch (s) {
    case OTA_STATE_CONNECTING:  return "连接服务器";
    case OTA_STATE_DOWNLOADING: return "下载中";
    case OTA_STATE_VERIFYING:   return "验证";
    case OTA_STATE_REBOOTING:   return "重启";
    case OTA_STATE_ERROR:       return "失败";
    default:                    return "";
    }
}

static void ota_poll_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_ota_overlay) return;
    ota_state_t st = ota_get_state();
    int pct = ota_get_progress();
    lv_bar_set_value(s_ota_progress_bar, pct, LV_ANIM_OFF);
    lv_label_set_text_fmt(s_ota_progress_lbl, "%d%%", pct);
    if (st == OTA_STATE_ERROR) {
        lv_label_set_text_fmt(s_ota_status_lbl, "失败：%s", ota_get_message());
    } else {
        lv_label_set_text(s_ota_status_lbl, ota_state_text(st));
    }
}

static void show_ota_overlay(lv_obj_t *parent)
{
    if (s_ota_overlay) return;
    s_ota_overlay = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_ota_overlay);
    lv_obj_set_size(s_ota_overlay, SCREEN_W, SCREEN_H);
    lv_obj_align(s_ota_overlay, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(s_ota_overlay, ui_theme_color_bg(), 0);
    lv_obj_set_style_bg_opa(s_ota_overlay, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_ota_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_foreground(s_ota_overlay);

    lv_obj_t *title = lv_label_create(s_ota_overlay);
    lv_label_set_text(title, "固件升级中");
    lv_obj_set_style_text_font(title, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(title, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(title, ui_theme_color_text(), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -80);

    s_ota_progress_bar = lv_bar_create(s_ota_overlay);
    lv_obj_set_size(s_ota_progress_bar, 320, 8);
    lv_obj_align(s_ota_progress_bar, LV_ALIGN_CENTER, 0, -20);
    lv_bar_set_range(s_ota_progress_bar, 0, 100);
    lv_obj_set_style_bg_color(s_ota_progress_bar, ui_theme_color_divider(), 0);
    lv_obj_set_style_bg_color(s_ota_progress_bar, COLOR_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_ota_progress_bar, 4, LV_PART_INDICATOR);

    s_ota_progress_lbl = lv_label_create(s_ota_overlay);
    lv_label_set_text(s_ota_progress_lbl, "0%");
    lv_obj_set_style_text_font(s_ota_progress_lbl, FONT_DIGITS_MD, 0);
    lv_obj_set_style_text_color(s_ota_progress_lbl, COLOR_ACCENT, 0);
    lv_obj_align(s_ota_progress_lbl, LV_ALIGN_CENTER, 0, 10);

    s_ota_status_lbl = lv_label_create(s_ota_overlay);
    lv_label_set_text(s_ota_status_lbl, "连接服务器");
    lv_obj_set_style_text_font(s_ota_status_lbl, FONT_CJK_SMALL, 0);
    lv_obj_set_style_text_letter_space(s_ota_status_lbl, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(s_ota_status_lbl, ui_theme_color_text_sub(), 0);
    lv_obj_align(s_ota_status_lbl, LV_ALIGN_CENTER, 0, 50);

    /* 250ms 轮询 OTA 状态 */
    lv_timer_create(ota_poll_cb, 250, NULL);
    (void)parent;
}

/* ---------- 长按 OTA 触发（含可见进度提示） ---------- */

static void hide_longpress_hint(void)
{
    if (s_longpress_hint) {
        lv_obj_delete(s_longpress_hint);
        s_longpress_hint = NULL;
    }
}

static void show_longpress_hint(int secs_left)
{
    if (!s_longpress_hint) {
        s_longpress_hint = lv_label_create(lv_screen_active());
        lv_obj_set_style_text_font(s_longpress_hint, FONT_CJK, 0);
        lv_obj_set_style_text_letter_space(s_longpress_hint, CJK_LETTER_SPACE, 0);
        lv_obj_set_style_text_color(s_longpress_hint, COLOR_ACCENT, 0);
        lv_obj_set_style_bg_color(s_longpress_hint, ui_theme_color_card(), 0);
        lv_obj_set_style_bg_opa(s_longpress_hint, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(s_longpress_hint, 16, 0);
        lv_obj_set_style_radius(s_longpress_hint, 16, 0);
        lv_obj_align(s_longpress_hint, LV_ALIGN_CENTER, 0, 0);
        lv_obj_move_foreground(s_longpress_hint);
    }
    lv_label_set_text_fmt(s_longpress_hint, "更新固件 %ds...", secs_left);
}

static void longpress_tick(lv_timer_t *t)
{
    s_press_secs++;
    ESP_LOGI(TAG, "OTA long-press %d/%d", s_press_secs, OTA_LONG_PRESS_SEC);
    show_longpress_hint(OTA_LONG_PRESS_SEC - s_press_secs);
    if (s_press_secs >= OTA_LONG_PRESS_SEC) {
        lv_timer_delete(t);
        s_longpress_timer = NULL;
        s_press_secs = 0;
        hide_longpress_hint();
        ESP_LOGI(TAG, "Triggering OTA from long-press");
        show_ota_overlay(NULL);
        ota_start(OTA_LATEST_URL);
    }
}

static void on_hot_press(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "OTA hot area PRESSED");
    if (s_longpress_timer) lv_timer_delete(s_longpress_timer);
    s_press_secs = 0;
    show_longpress_hint(OTA_LONG_PRESS_SEC);
    s_longpress_timer = lv_timer_create(longpress_tick, 1000, NULL);
}

static void on_hot_release(lv_event_t *e)
{
    (void)e;
    if (s_longpress_timer) {
        lv_timer_delete(s_longpress_timer);
        s_longpress_timer = NULL;
        ESP_LOGI(TAG, "OTA long-press canceled (released at %d s)", s_press_secs);
    }
    s_press_secs = 0;
    hide_longpress_hint();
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

    /* 右上角 80×80 透明热区，长按 5 秒触发 OTA。
     * 单击不响应任何事件（只长按生效），避免误触。 */
    lv_obj_t *hot = lv_obj_create(parent);
    lv_obj_remove_style_all(hot);
    lv_obj_set_size(hot, 80, 80);
    lv_obj_align(hot, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_set_style_bg_opa(hot, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(hot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hot, on_hot_press,   LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(hot, on_hot_release, LV_EVENT_RELEASED, NULL);

    ESP_LOGI(TAG, "Door page created (centered %dx%d button + OTA hot corner)", BTN_SIZE, BTN_SIZE);
}
