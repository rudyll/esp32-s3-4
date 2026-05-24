/*
 * ui_main.c — 主屏构造
 *
 * Phase 1.1 结构：
 *   screen
 *     └─ tabview (full screen, 底部 tab bar)
 *           ├─ tab "Home"   → page_home
 *           ├─ tab "Scenes" → page_scenes
 *           └─ tab "Music"  → page_music
 *
 * tab bar 用默认样式，Phase 6 抛光时会改为点状指示 + 开门按钮浮层。
 */

#include "ui_main.h"
#include "ui_theme.h"
#include "page_home.h"
#include "page_scenes.h"
#include "page_music.h"
#include "page_door.h"
#include "esp_log.h"

static const char *TAG = "ui_main";

/* 音乐页懒加载：page_music_create 涉及 ha_state_watch / metadata 注册 / 1s timer，
 * 用户不进 Music 标签前不需要消耗资源。第一次切到 Music 时才 create。 */
#define TAB_IDX_MUSIC   2
static lv_obj_t *s_tab_music = NULL;
static bool s_music_created = false;

static void on_tab_change(lv_event_t *e)
{
    lv_obj_t *tv = lv_event_get_target(e);
    uint32_t idx = lv_tabview_get_tab_act(tv);
    if (idx == TAB_IDX_MUSIC && !s_music_created && s_tab_music) {
        ESP_LOGI(TAG, "first Music tab activation — lazy create");
        page_music_create(s_tab_music);
        s_music_created = true;
    }
}

void ui_main_init(void)
{
    lv_obj_t *scr = lv_screen_active();

    /* 全屏背景色 */
    lv_obj_set_style_bg_color(scr, ui_theme_color_bg(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    /* 关掉滚动条 */
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);

    /* Tabview：tab bar 在底部 */
    lv_obj_t *tv = lv_tabview_create(scr);
    lv_tabview_set_tab_bar_position(tv, LV_DIR_BOTTOM);
    lv_tabview_set_tab_bar_size(tv, BOTTOM_BAR_H);
    lv_obj_set_size(tv, SCREEN_W, SCREEN_H);
    lv_obj_set_style_bg_color(tv, ui_theme_color_bg(), 0);
    lv_obj_set_style_bg_opa(tv, LV_OPA_COVER, 0);

    /* tab bar 样式：底色 = 卡片色，去除内置边框；字体改为中文 */
    lv_obj_t *bar = lv_tabview_get_tab_bar(tv);
    lv_obj_set_style_bg_color(bar, ui_theme_color_card(), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_style_text_font(bar, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(bar, CJK_LETTER_SPACE, 0);

    /* 内容区滚动动画延长到 300ms，比默认更显式 iOS-滑动感 */
    lv_obj_t *content = lv_tabview_get_content(tv);
    lv_obj_set_style_anim_duration(content, ANIM_NORMAL_MS, 0);

    /* 添加四页 */
    lv_obj_t *tab_home   = lv_tabview_add_tab(tv, "主页");
    lv_obj_t *tab_scenes = lv_tabview_add_tab(tv, "场景");
    lv_obj_t *tab_music  = lv_tabview_add_tab(tv, "音乐");
    lv_obj_t *tab_door   = lv_tabview_add_tab(tv, "门锁");

    /* 每页统一去掉内边距，让 page 内部自己控制 */
    lv_obj_t *tabs[] = {tab_home, tab_scenes, tab_music, tab_door};
    for (size_t i = 0; i < sizeof(tabs) / sizeof(tabs[0]); ++i) {
        lv_obj_set_style_bg_color(tabs[i], ui_theme_color_bg(), 0);
        lv_obj_set_style_bg_opa(tabs[i], LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(tabs[i], 0, 0);
        lv_obj_set_scrollbar_mode(tabs[i], LV_SCROLLBAR_MODE_OFF);
    }

    /* 装载每页内容（Music 懒加载，等用户点 tab 才 create） */
    page_home_create(tab_home);
    page_scenes_create(tab_scenes);
    page_door_create(tab_door);

    s_tab_music = tab_music;
    lv_obj_add_event_cb(tv, on_tab_change, LV_EVENT_VALUE_CHANGED, NULL);
}
