/*
 * page_scenes.c — Phase 4 场景页
 *
 * 2×3 网格 6 个磁贴：每个磁贴 = 大图标（顶部居中，主题色）+ 标签（底部居中）。
 * 单击磁贴 → 调用 HA service，磁贴整体闪一下做反馈。
 */

#include "page_scenes.h"
#include "ui_theme.h"
#include "../services/ha_ws_client.h"
#include "esp_log.h"
#include <stdint.h>

static const char *TAG = "page_scenes";

typedef struct {
    const char *label;
    const char *icon;          /* ICON_* 字符串（FONT_ICON 字体） */
    uint32_t    color;         /* 主题色 RGB */
    const char *domain;
    const char *service;
    const char *entity_id;
} scene_def_t;

static const scene_def_t SCENES[] = {
    /* label          icon              color        domain    service        entity_id */
    { "关灯",       ICON_MOON_STARS,  0x6C7DD9,    "light",  "turn_off",    "light.deng_guang" },        /* 蓝紫 */
    { "关空调",     ICON_POWER,       0xEF5350,    "script", "turn_on",     "script.1779409824056" },    /* 红 */
    { "餐厅吊灯",   ICON_LIGHTBULB,   0xFFC107,    "light",  "toggle",      "light.can_ting_diao_deng" }, /* 暖琥珀 */
    { "会客模式",   ICON_CONFETTI,    0xFF8A65,    "scene",  "turn_on",     "scene.ke_ting_hui_ke_mo_shi" }, /* 派对珊瑚橙 */
    { "观影模式",   ICON_FILM_SLATE,  0x9575CD,    "scene",  "turn_on",     "scene.ke_ting_guan_ying_mo_shi" }, /* 紫 */
    { "温馨模式",   ICON_COUCH,       0xFF7043,    "scene",  "turn_on",     "scene.can_ting_wen_xin_mo_shi" },  /* 沙发暖橙 */
};
#define N_SCENES (sizeof(SCENES) / sizeof(SCENES[0]))

#define TILE_W      220
#define TILE_H      116
#define TILE_GAP    12
#define FEEDBACK_MS 1000

/* 反馈复位 */
static void reset_tile_cb(lv_timer_t *t)
{
    lv_obj_t *tile = (lv_obj_t *)lv_timer_get_user_data(t);
    lv_obj_set_style_bg_color(tile, ui_theme_color_card(), 0);
    /* 子对象：[0]=icon, [1]=label */
    int idx = (int)(intptr_t)lv_obj_get_user_data(tile);
    if (idx >= 0 && idx < (int)N_SCENES) {
        lv_obj_t *icon  = lv_obj_get_child(tile, 0);
        lv_obj_t *label = lv_obj_get_child(tile, 1);
        if (icon)  lv_obj_set_style_text_color(icon,  lv_color_hex(SCENES[idx].color), 0);
        if (label) lv_obj_set_style_text_color(label, ui_theme_color_text(), 0);
    }
    lv_timer_delete(t);
}

static void on_scene_click(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= (int)N_SCENES) return;
    const scene_def_t *s = &SCENES[idx];
    ESP_LOGI(TAG, "scene[%d] %s.%s -> %s", idx, s->domain, s->service, s->entity_id);
    ha_ws_call_service(s->domain, s->service, s->entity_id);

    /* 视觉反馈：磁贴变主题色 + icon/文字白色 */
    lv_obj_t *tile = lv_event_get_target(e);
    lv_obj_set_style_bg_color(tile, lv_color_hex(s->color), 0);
    lv_obj_t *icon  = lv_obj_get_child(tile, 0);
    lv_obj_t *label = lv_obj_get_child(tile, 1);
    if (icon)  lv_obj_set_style_text_color(icon,  lv_color_hex(0xFFFFFF), 0);
    if (label) lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);

    lv_timer_t *t = lv_timer_create(reset_tile_cb, FEEDBACK_MS, tile);
    lv_timer_set_repeat_count(t, 1);
}

void page_scenes_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, ui_theme_color_bg(), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    int x_offset = (SCREEN_W - 2 * TILE_W - TILE_GAP) / 2;
    int tab_h = SCREEN_H - BOTTOM_BAR_H;
    int total_h = 3 * TILE_H + 2 * TILE_GAP;
    int y_offset = (tab_h - total_h) / 2;

    for (size_t i = 0; i < N_SCENES; ++i) {
        int row = i / 2;
        int col = i % 2;

        lv_obj_t *tile = lv_obj_create(parent);
        lv_obj_remove_style_all(tile);
        lv_obj_set_size(tile, TILE_W, TILE_H);
        lv_obj_set_pos(tile,
                       x_offset + col * (TILE_W + TILE_GAP),
                       y_offset + row * (TILE_H + TILE_GAP));
        lv_obj_set_style_radius(tile, RADIUS_CARD, 0);
        lv_obj_set_style_bg_color(tile, ui_theme_color_card(), 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(tile, 0, 0);
        lv_obj_set_style_pad_all(tile, 0, 0);
        lv_obj_set_scrollbar_mode(tile, LV_SCROLLBAR_MODE_OFF);
        lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(tile, (void *)(intptr_t)i);

        /* 子对象 [0]: 图标（大字号，主题色，磁贴上半部分） */
        lv_obj_t *icon = lv_label_create(tile);
        lv_label_set_text(icon, SCENES[i].icon);
        lv_obj_set_style_text_font(icon, FONT_ICON, 0);
        lv_obj_set_style_text_color(icon, lv_color_hex(SCENES[i].color), 0);
        lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 22);
        lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE);

        /* 子对象 [1]: 标签（底部居中） */
        lv_obj_t *label = lv_label_create(tile);
        lv_label_set_text(label, SCENES[i].label);
        lv_obj_set_style_text_font(label, FONT_CJK, 0);
        lv_obj_set_style_text_letter_space(label, CJK_LETTER_SPACE, 0);
        lv_obj_set_style_text_color(label, ui_theme_color_text(), 0);
        lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -16);
        lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_add_event_cb(tile, on_scene_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }

    ESP_LOGI(TAG, "Scenes page created (%d tiles)", (int)N_SCENES);
}
