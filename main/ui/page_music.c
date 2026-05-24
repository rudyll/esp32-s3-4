/*
 * page_music.c — Phase 5 音乐控制页
 *
 * 实体：media_player.denon_avr_x3700h（客厅天龙功放）
 *
 * 布局（iOS Now Playing 风）：
 *   顶部大字：当前状态（Playing / Paused / Idle）
 *   中行控制：⏮  ▶/❚❚  ⏭
 *   底部音量：Vol -    Vol +
 *
 * 数据流：
 *   ha_state_watch 注册（NULL callback，靠 LVGL timer poll cache）
 *   LVGL timer 1s 拉 ha_state_get，更新 state 标签 + 切换播放/暂停图标
 *
 * Phase 5 简化版：不显示 title/artist（需要 attribute 缓存，Phase 6 抛光时加）
 */

#include "page_music.h"
#include "ui_theme.h"
#include "../services/ha_state.h"
#include "../services/ha_ws_client.h"
#include "../services/media_state.h"
#include "../services/music_cover.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "page_music";

#define ENT_PLAYER      "media_player.denon_avr_x3700h_3"   /* Music Assistant：播放控制 + 歌名/艺术家 */
#define ENT_VOLUME      "media_player.denon_avr_x3700h"     /* AVR 自身：音量 + mute（MA 不支持 mute） */
#define BTN_BIG_SIZE    96
#define BTN_SMALL_SIZE  64

static lv_obj_t *s_cover_img   = NULL;
static uint32_t  s_cover_ver_last = 0;
static lv_obj_t *s_state_label = NULL;
static lv_obj_t *s_title_label = NULL;
static lv_obj_t *s_artist_label = NULL;
static lv_obj_t *s_play_icon = NULL;   /* 中央按钮图标，根据 state 切换 ▶/❚❚ */
static lv_obj_t *s_volume_minus = NULL;
static lv_obj_t *s_volume_plus  = NULL;
static lv_obj_t *s_volume_label = NULL;
static lv_obj_t *s_mute_icon = NULL;   /* 喇叭图标，可点击切换 mute */
static lv_obj_t *s_progress_bar = NULL;
static lv_obj_t *s_time_now = NULL;
static lv_obj_t *s_time_total = NULL;
static lv_obj_t *s_shuffle_icon = NULL;   /* shuffle toggle，FONT_ICON */
static lv_obj_t *s_shuffle_dot  = NULL;   /* ON 时显示的小圆点指示器（iOS Music 风） */

/* 控制 service 表 */
typedef enum {
    ACT_PREV, ACT_PLAY_PAUSE, ACT_NEXT
} action_t;

static void call_action(action_t a)
{
    const char *service = NULL;
    switch (a) {
    case ACT_PREV:       service = "media_previous_track"; break;
    case ACT_PLAY_PAUSE: service = "media_play_pause";     break;
    case ACT_NEXT:       service = "media_next_track";     break;
    }
    ESP_LOGI(TAG, "media_player.%s -> %s", service, ENT_PLAYER);
    ha_ws_call_service("media_player", service, ENT_PLAYER);
}

static void on_btn_click(lv_event_t *e)
{
    action_t a = (action_t)(intptr_t)lv_event_get_user_data(e);
    call_action(a);
}

/* 状态文本归一化 */
static const char *pretty_state(const char *s)
{
    if (!s) return "--";
    if (strcmp(s, "playing") == 0) return "播放中";
    if (strcmp(s, "paused") == 0)  return "已暂停";
    if (strcmp(s, "idle") == 0)    return "空闲";
    if (strcmp(s, "off") == 0)     return "关闭";
    if (strcmp(s, "standby") == 0) return "待机";
    return s;
}

static void poll_ui_cb(lv_timer_t *t)
{
    (void)t;
    const char *s = ha_state_get(ENT_PLAYER);
    lv_label_set_text(s_state_label, pretty_state(s));
    /* 中央按钮在播放时显示暂停图标，其它状态显示播放 */
    bool is_playing = (s && strcmp(s, "playing") == 0);
    lv_label_set_text(s_play_icon, is_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);

    /* 歌曲名 / 艺术家：来自 media_state（ha_ws fast_extract 时填的） */
    const char *title = NULL, *artist = NULL;
    media_state_get(&title, &artist);
    lv_label_set_text(s_title_label,  (title  && title[0])  ? title  : "");
    lv_label_set_text(s_artist_label, (artist && artist[0]) ? artist : "");

    /* 音量从外部同步（每次点击 ± 按钮才发包，不再用 slider 高频更新） */
    float vol = media_state_get_volume();
    if (vol >= 0) {
        int v = (int)(vol * 100 + 0.5f);
        lv_label_set_text_fmt(s_volume_label, "%d%%", v);
    }

    /* mute icon 状态 */
    bool muted = media_state_get_muted();
    lv_label_set_text(s_mute_icon, muted ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_color(s_mute_icon,
        muted ? COLOR_ACCENT : ui_theme_color_text_sub(), 0);

    /* shuffle 状态：ON = 鲜绿色 + 下方圆点；OFF = 灰 + 圆点隐藏。
     * 圆点 + 色彩双重指示，远比单纯颜色变化更明显（iOS Music 同款做法）。 */
    bool sh = media_state_get_shuffle();
    lv_obj_set_style_text_color(s_shuffle_icon,
        sh ? lv_color_hex(0x34C759) : ui_theme_color_text_sub(), 0);
    if (sh) lv_obj_remove_flag(s_shuffle_dot, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(s_shuffle_dot,    LV_OBJ_FLAG_HIDDEN);

    /* 播放进度（本地推算让 playing 时实时移动） */
    float dur = media_state_get_duration();
    float pos = media_state_get_position(is_playing);
    if (dur > 0 && pos >= 0) {
        int pct = (int)(pos * 100 / dur + 0.5f);
        if (pct > 100) pct = 100;
        lv_bar_set_value(s_progress_bar, pct, LV_ANIM_OFF);
        int p = (int)pos, d = (int)dur;
        lv_label_set_text_fmt(s_time_now,   "%d:%02d", p / 60, p % 60);
        lv_label_set_text_fmt(s_time_total, "%d:%02d", d / 60, d % 60);
    } else {
        lv_bar_set_value(s_progress_bar, 0, LV_ANIM_OFF);
        lv_label_set_text(s_time_now, "");
        lv_label_set_text(s_time_total, "");
    }

    /* 喂 watchdog */
    extern void watchdog_kick(void);
    watchdog_kick();
}

static void on_mute_click(lv_event_t *e)
{
    (void)e;
    bool now_muted = media_state_get_muted();
    ha_ws_set_mute(ENT_VOLUME, !now_muted);   /* mute 走 AVR */
}

static void on_shuffle_click(lv_event_t *e)
{
    (void)e;
    bool now_on = media_state_get_shuffle();
    ha_ws_set_shuffle(ENT_PLAYER, !now_on);
    /* 本地立即反映，UI 不等 HA 回推（poll 之后会被真值覆盖） */
    media_state_set_shuffle(!now_on);
}

static void on_vol_step(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);   /* +5 / -5 */
    float vol = media_state_get_volume();
    if (vol < 0) vol = 0;
    int v = (int)(vol * 100 + 0.5f) + delta;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    /* 立即反映到 UI（不等 HA 回推） */
    media_state_set_volume(v / 100.0f);
    lv_label_set_text_fmt(s_volume_label, "%d%%", v);
    ha_ws_set_volume(ENT_VOLUME, v / 100.0f);
}

/* 创建一个圆形图标按钮，返回按钮内部的 label（用于动态改图标）。
 * 按下时背景变驼色 + 图标变白，提供清晰的视觉反馈（避免用户连按误判）。 */
static lv_obj_t *make_btn(lv_obj_t *parent, int size, const char *sym, action_t action, int x, int y)
{
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, size, size);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, ui_theme_color_card(), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, COLOR_ACCENT, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_set_scrollbar_mode(btn, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *icon = lv_label_create(btn);
    lv_label_set_text(icon, sym);
    lv_obj_set_style_text_font(icon, FONT_HUGE, 0);
    lv_obj_set_style_text_color(icon, ui_theme_color_text(), 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_center(icon);
    lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_add_event_cb(btn, on_btn_click, LV_EVENT_CLICKED, (void *)(intptr_t)action);
    return icon;
}

void page_music_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, ui_theme_color_bg(), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    /* 封面图暂时禁用 — 持续制造 I2C/网络/LVGL 干扰，等 SD 卡接入后再做。
     * music_cover 服务文件保留，set_url 会因为 s_initialized=false 静默 no-op。 */
    s_cover_img = NULL;

    /* state 小字（"播放中"/"已暂停"/"空闲"），CJK 字体 */
    s_state_label = lv_label_create(parent);
    lv_label_set_text(s_state_label, "--");
    lv_obj_set_style_text_font(s_state_label, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(s_state_label, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(s_state_label, ui_theme_color_text_sub(), 0);
    lv_obj_align(s_state_label, LV_ALIGN_TOP_MID, 0, 56);

    /* 歌曲名 — CJK 字体（支持中文歌名，代价是字号 20 不如 montserrat_28 大气） */
    s_title_label = lv_label_create(parent);
    lv_label_set_text(s_title_label, "");
    lv_obj_set_style_text_font(s_title_label, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(s_title_label, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(s_title_label, ui_theme_color_text(), 0);
    lv_obj_set_size(s_title_label, SCREEN_W - 32, 32);
    lv_label_set_long_mode(s_title_label, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(s_title_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_title_label, LV_ALIGN_TOP_MID, 0, 86);

    /* 艺术家 — 用小号 CJK，长名截断为 "..."（不再滚动，避免视线跟着乱动） */
    s_artist_label = lv_label_create(parent);
    lv_label_set_text(s_artist_label, "");
    lv_obj_set_style_text_font(s_artist_label, FONT_CJK_SMALL, 0);
    lv_obj_set_style_text_letter_space(s_artist_label, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(s_artist_label, ui_theme_color_text_sub(), 0);
    lv_obj_set_size(s_artist_label, SCREEN_W - 32, 20);
    lv_label_set_long_mode(s_artist_label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_artist_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_artist_label, LV_ALIGN_TOP_MID, 0, 122);

    /* 进度条 */
    s_progress_bar = lv_bar_create(parent);
    lv_obj_set_size(s_progress_bar, SCREEN_W - 100, 2);
    lv_obj_align(s_progress_bar, LV_ALIGN_TOP_MID, 0, 160);
    lv_bar_set_range(s_progress_bar, 0, 100);
    lv_bar_set_value(s_progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_progress_bar, ui_theme_color_divider(), 0);
    lv_obj_set_style_bg_color(s_progress_bar, ui_theme_color_text_sub(), LV_PART_INDICATOR);

    /* 时间标签 */
    s_time_now = lv_label_create(parent);
    lv_label_set_text(s_time_now, "");
    lv_obj_set_style_text_font(s_time_now, FONT_DIGITS_SM, 0);
    lv_obj_set_style_text_color(s_time_now, ui_theme_color_text_sub(), 0);
    lv_obj_align(s_time_now, LV_ALIGN_TOP_LEFT, 44, 168);

    s_time_total = lv_label_create(parent);
    lv_label_set_text(s_time_total, "");
    lv_obj_set_style_text_font(s_time_total, FONT_DIGITS_SM, 0);
    lv_obj_set_style_text_color(s_time_total, ui_theme_color_text_sub(), 0);
    lv_obj_align(s_time_total, LV_ALIGN_TOP_RIGHT, -44, 168);

    /* 控制行 */
    int cy = 200;
    int center_x = SCREEN_W / 2 - BTN_BIG_SIZE / 2;
    int side_y = cy + (BTN_BIG_SIZE - BTN_SMALL_SIZE) / 2;
    make_btn(parent, BTN_SMALL_SIZE, LV_SYMBOL_PREV, ACT_PREV,
             center_x - BTN_SMALL_SIZE - 24, side_y);
    s_play_icon = make_btn(parent, BTN_BIG_SIZE, LV_SYMBOL_PLAY, ACT_PLAY_PAUSE,
                           center_x, cy);
    make_btn(parent, BTN_SMALL_SIZE, LV_SYMBOL_NEXT, ACT_NEXT,
             center_x + BTN_BIG_SIZE + 24, side_y);

    /* shuffle：左角辅控件，与 PREV/NEXT 中心同 y。ON 时图标变绿 + 下方圆点显示 */
    int aux_top_y = side_y + BTN_SMALL_SIZE / 2 - 12;   /* icon 24 高，centerline 对齐 PREV */
    int aux_x     = 36;

    s_shuffle_icon = lv_label_create(parent);
    lv_label_set_text(s_shuffle_icon, ICON_SHUFFLE);
    lv_obj_set_style_text_font(s_shuffle_icon, FONT_ICON, 0);
    lv_obj_set_style_text_color(s_shuffle_icon, ui_theme_color_text_sub(), 0);
    lv_obj_set_pos(s_shuffle_icon, aux_x, aux_top_y);
    lv_obj_set_ext_click_area(s_shuffle_icon, 16);
    lv_obj_add_flag(s_shuffle_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_shuffle_icon, on_shuffle_click, LV_EVENT_CLICKED, NULL);

    s_shuffle_dot = lv_obj_create(parent);
    lv_obj_remove_style_all(s_shuffle_dot);
    lv_obj_set_size(s_shuffle_dot, 4, 4);
    lv_obj_set_style_radius(s_shuffle_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_shuffle_dot, lv_color_hex(0x34C759), 0);
    lv_obj_set_style_bg_opa(s_shuffle_dot, LV_OPA_COVER, 0);
    lv_obj_set_pos(s_shuffle_dot, aux_x + 10, aux_top_y + 28);   /* icon 下方居中 */
    lv_obj_add_flag(s_shuffle_dot, LV_OBJ_FLAG_HIDDEN);          /* 默认 OFF */
    lv_obj_remove_flag(s_shuffle_dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* 音量行：与控制行同宽（~272 px）。喇叭 icon 左 + slider 中 + 数值右 */
    int vol_y = 326;
    int vol_left_x  = center_x - BTN_SMALL_SIZE - 24;    /* 与最左控制按钮左边对齐 */

    s_mute_icon = lv_label_create(parent);
    lv_label_set_text(s_mute_icon, LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_font(s_mute_icon, FONT_BODY, 0);
    lv_obj_set_style_text_color(s_mute_icon, ui_theme_color_text_sub(), 0);
    lv_obj_set_style_text_color(s_mute_icon, COLOR_ACCENT, LV_STATE_PRESSED);
    lv_obj_set_pos(s_mute_icon, vol_left_x, vol_y);
    /* 扩大点击区域：用一个透明热区盖在 icon 上 */
    lv_obj_set_ext_click_area(s_mute_icon, 16);
    lv_obj_add_flag(s_mute_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_mute_icon, on_mute_click, LV_EVENT_CLICKED, NULL);

    /* 音量 - / + 圆形按钮，中间放百分比标签。每次点击 ±5%，单次 WS 包，不会过载。 */
    int btn_size = 44;
    int vol_center = SCREEN_W / 2;

    s_volume_minus = lv_obj_create(parent);
    lv_obj_remove_style_all(s_volume_minus);
    lv_obj_set_size(s_volume_minus, btn_size, btn_size);
    lv_obj_set_pos(s_volume_minus, vol_center - 90, vol_y - 6);
    lv_obj_set_style_radius(s_volume_minus, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_volume_minus, ui_theme_color_card(), 0);
    lv_obj_set_style_bg_opa(s_volume_minus, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_volume_minus, COLOR_ACCENT, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(s_volume_minus, 0, 0);
    lv_obj_add_flag(s_volume_minus, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *minus_lbl = lv_label_create(s_volume_minus);
    lv_label_set_text(minus_lbl, LV_SYMBOL_MINUS);
    lv_obj_set_style_text_font(minus_lbl, FONT_BODY, 0);
    lv_obj_set_style_text_color(minus_lbl, ui_theme_color_text(), 0);
    lv_obj_set_style_text_color(minus_lbl, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_center(minus_lbl);
    lv_obj_add_event_cb(s_volume_minus, on_vol_step, LV_EVENT_CLICKED, (void*)(intptr_t)-5);

    s_volume_plus = lv_obj_create(parent);
    lv_obj_remove_style_all(s_volume_plus);
    lv_obj_set_size(s_volume_plus, btn_size, btn_size);
    lv_obj_set_pos(s_volume_plus, vol_center + 46, vol_y - 6);
    lv_obj_set_style_radius(s_volume_plus, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_volume_plus, ui_theme_color_card(), 0);
    lv_obj_set_style_bg_opa(s_volume_plus, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_volume_plus, COLOR_ACCENT, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(s_volume_plus, 0, 0);
    lv_obj_add_flag(s_volume_plus, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *plus_lbl = lv_label_create(s_volume_plus);
    lv_label_set_text(plus_lbl, LV_SYMBOL_PLUS);
    lv_obj_set_style_text_font(plus_lbl, FONT_BODY, 0);
    lv_obj_set_style_text_color(plus_lbl, ui_theme_color_text(), 0);
    lv_obj_set_style_text_color(plus_lbl, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_center(plus_lbl);
    lv_obj_add_event_cb(s_volume_plus, on_vol_step, LV_EVENT_CLICKED, (void*)(intptr_t)+5);

    /* 音量数字标签 — 居中显示在两个按钮中间 */
    s_volume_label = lv_label_create(parent);
    lv_label_set_text(s_volume_label, "--%");
    lv_obj_set_style_text_font(s_volume_label, FONT_DIGITS_MD, 0);
    lv_obj_set_style_text_color(s_volume_label, ui_theme_color_text(), 0);
    lv_obj_align(s_volume_label, LV_ALIGN_TOP_MID, 0, vol_y + 8);

    /* 标记 MA 实体为 title/artist/position 的唯一来源（避免 AVR 推送覆盖真歌名） */
    ha_ws_set_metadata_entity(ENT_PLAYER);

    /* watched 实体（state 缓存 + 触发 fast_extract 走 attribute 提取） */
    ha_state_watch(ENT_PLAYER, NULL, NULL);
    ha_state_watch(ENT_VOLUME, NULL, NULL);
    lv_timer_t *t = lv_timer_create(poll_ui_cb, 1000, NULL);
    lv_timer_ready(t);

    ESP_LOGI(TAG, "Music page created (entity=%s)", ENT_PLAYER);
}
