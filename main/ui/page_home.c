/*
 * page_home.c — Phase 3 主页（iOS 锁屏风）
 *
 * 布局：
 *   ┌─────────────────────┐
 *   │                     │
 *   │      14:38          │  巨大时间 (montserrat 48)
 *   │       WED           │  周几小字
 *   │  ─────────────      │
 *   │  Sunny  23°  56%    │  天气 / 温度 / 湿度
 *   │  ─────────────      │
 *   │  8 Lights  3 AC     │  灯 / 空调（出门检查用）
 *   └─────────────────────┘
 *
 * 稳定性设计（关键）：
 *   HA 推送时的 ha_state callback 在 WS 线程，**不调 LVGL**，只更新内存。
 *   一个 LVGL timer 每 1s 跑一次，在 LVGL 线程拉 ha_state_get + 重算计数，
 *   更新 UI 标签。这样 HA 启动时的 state 风暴不会让 LVGL 任务被锁竞争拖垮。
 */

#include "page_home.h"
#include "ui_theme.h"
#include "../services/ha_state.h"
#include "../services/watchdog.h"
#include "../services/lunar.h"
#include "esp_log.h"
#include <time.h>
#include <string.h>
#include <stdatomic.h>

static const char *TAG = "page_home";

#define ENT_WEATHER     "weather.forecast_tian_e_hu_hua_yuan"
/* 室内（新风回风端） */
#define ENT_IN_TEMP     "sensor.ke_ting_xin_feng_xi_tong_hui_feng_wen_du"
#define ENT_IN_HUM      "sensor.ke_ting_xin_feng_xi_tong_hui_feng_shi_du"
#define ENT_IN_PM25     "sensor.ke_ting_xin_feng_xi_tong_hui_feng_pm2_5"
/* 室外（新风室外端 sensor） */
#define ENT_OUT_TEMP    "sensor.ke_ting_xin_feng_xi_tong_shi_wai_wen_du"
#define ENT_OUT_HUM     "sensor.ke_ting_xin_feng_xi_tong_shi_wai_shi_du"
#define ENT_OUT_PM25    "sensor.ke_ting_xin_feng_xi_tong_shi_wai_pm2_5"

/* PM2.5 对比着色：好的鲜绿，差的鲜红（iOS 风格） */
#define COLOR_GOOD      lv_color_hex(0x34C759)
#define COLOR_BAD       lv_color_hex(0xFF3B30)

/* 列布局（屏 480px）：prefix 单图标 + 3 个 [icon+value] cell。
 * 各 cell 边界固定，cell 内 icon 锁左、数值锁右，列位置永不跳。 */
#define COL_PREFIX_X    70
#define COL_PREFIX_W    40
#define COL_TEMP_X      130
#define COL_TEMP_W      80
#define COL_HUM_X       230
#define COL_HUM_W       80
#define COL_PM_X        330
#define COL_PM_W        80

#define PREFIX_CLIMATE  "climate."
#define PREFIX_LIGHT    "light."

#define MAX_CLIMATES    16
#define MAX_LIGHTS      80

static lv_obj_t *s_time_label = NULL;
static lv_obj_t *s_date_label = NULL;
static lv_obj_t *s_lunar_label = NULL;          /* 农历日 + 节气 */
static lv_obj_t *s_weather_icon  = NULL;        /* 天气图标（state 映射） */
static lv_obj_t *s_weather_label = NULL;        /* 天气状态 "Sunny" */

/* IN/OUT 行 cell：每个 cell 有 icon label 和 value label，分别存以便阈值动态变色 */
static lv_obj_t *s_in_prefix, *s_out_prefix;
static lv_obj_t *s_in_temp_icon, *s_in_temp_val;
static lv_obj_t *s_in_hum_icon,  *s_in_hum_val;
static lv_obj_t *s_in_pm_icon,   *s_in_pm_val;
static lv_obj_t *s_out_temp_icon, *s_out_temp_val;
static lv_obj_t *s_out_hum_icon,  *s_out_hum_val;
static lv_obj_t *s_out_pm_icon,   *s_out_pm_val;

static lv_obj_t *s_lights_count = NULL;
static lv_obj_t *s_ac_count     = NULL;

/* 空调 / 灯 状态表（WS 线程写，LVGL 线程读；bool 写为原子，count volatile）。
 * active=false 表示当前 unavailable/unknown，从计数排除（之前会出现在 total 但永远 off）。 */
typedef struct {
    char entity_id[64];
    bool on;
    bool active;
} dev_entry_t;

static dev_entry_t s_climates[MAX_CLIMATES];
static volatile int s_climate_count = 0;

static dev_entry_t s_lights[MAX_LIGHTS];
static volatile int s_light_count = 0;

static const char *weekday_zh[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
static const char *month_zh[]   = {"1月", "2月", "3月", "4月", "5月", "6月",
                                   "7月", "8月", "9月", "10月", "11月", "12月"};

/* HA weather state → 中文 */
static const char *weather_zh(const char *s)
{
    if (!s) return "--";
    if (strcmp(s, "sunny") == 0)        return "晴";
    if (strcmp(s, "clear") == 0)        return "晴";
    if (strcmp(s, "clear-night") == 0)  return "晴夜";
    if (strcmp(s, "partlycloudy") == 0) return "多云";
    if (strcmp(s, "cloudy") == 0)       return "阴";
    if (strcmp(s, "rainy") == 0)        return "雨";
    if (strcmp(s, "pouring") == 0)      return "大雨";
    if (strcmp(s, "snowy") == 0)        return "雪";
    if (strcmp(s, "snowy-rainy") == 0)  return "雨夹雪";
    if (strcmp(s, "fog") == 0)          return "雾";
    if (strcmp(s, "lightning") == 0)    return "雷";
    if (strcmp(s, "lightning-rainy") == 0) return "雷雨";
    if (strcmp(s, "windy") == 0)        return "大风";
    if (strcmp(s, "windy-variant") == 0) return "大风";
    if (strcmp(s, "hail") == 0)         return "冰雹";
    if (strcmp(s, "exceptional") == 0)  return "异常";
    return s;
}

/* HA weather state → 图标 + 颜色。state 是 HA 标准枚举。
 * 夜间（hour<6 || hour>=19）对部分白天图标切换为月亮版。
 * 配色用 Material 中等饱和度，在暖米白 bg 上不刺眼也不灰暗。 */
typedef struct {
    const char *icon;
    lv_color_t  color;
} weather_visual_t;

static weather_visual_t weather_visual_for(const char *state, int hour)
{
    if (!state)
        return (weather_visual_t){ICON_CLOUD, lv_color_hex(0x90A4AE)};
    bool night = (hour < 6 || hour >= 19);
    if (strcmp(state, "sunny") == 0 || strcmp(state, "clear") == 0)
        return night
            ? (weather_visual_t){ICON_MOON, lv_color_hex(0x78909C)}
            : (weather_visual_t){ICON_SUN,  lv_color_hex(0xFFAB00)};
    if (strcmp(state, "clear-night") == 0)
        return (weather_visual_t){ICON_MOON, lv_color_hex(0x78909C)};
    if (strstr(state, "partlycloudy") || strstr(state, "partly"))
        return night
            ? (weather_visual_t){ICON_CLOUD_MOON, lv_color_hex(0x78909C)}
            : (weather_visual_t){ICON_CLOUD_SUN,  lv_color_hex(0xFFB300)};
    if (strstr(state, "cloud"))
        return (weather_visual_t){ICON_CLOUD, lv_color_hex(0x90A4AE)};
    if (strstr(state, "rain") || strstr(state, "pour"))
        return (weather_visual_t){ICON_CLOUD_RAIN, lv_color_hex(0x29B6F6)};
    if (strstr(state, "snow") || strstr(state, "hail"))
        return (weather_visual_t){ICON_CLOUD_SNOW, lv_color_hex(0x81D4FA)};
    if (strstr(state, "fog")  || strstr(state, "mist"))
        return (weather_visual_t){ICON_CLOUD_FOG, lv_color_hex(0xB0BEC5)};
    if (strstr(state, "light") || strstr(state, "thunder"))
        return (weather_visual_t){ICON_LIGHTNING, lv_color_hex(0xFFC107)};
    if (strstr(state, "wind"))
        return (weather_visual_t){ICON_WIND, lv_color_hex(0x90CAF9)};
    return (weather_visual_t){ICON_CLOUD, lv_color_hex(0x90A4AE)};
}

/* 通用：维护设备表，标记 on/off + active。
 * unavailable/unknown 视为非活跃，从 total/on 计数都排除（避免离线设备虚增总数）。
 * 首次见到就是 unavailable 的实体不入表（防 MAX 名额被离线设备占满）。 */
static void dev_update(dev_entry_t *tbl, int max, volatile int *count_ptr,
                       const char *entity_id, const char *new_state)
{
    bool unavail = (strcmp(new_state, "unavailable") == 0
                 || strcmp(new_state, "unknown") == 0);

    int idx = -1;
    int count = *count_ptr;
    for (int i = 0; i < count; ++i) {
        if (strcmp(tbl[i].entity_id, entity_id) == 0) { idx = i; break; }
    }
    if (idx < 0) {
        if (unavail) return;
        if (count >= max) return;
        idx = count;
        strncpy(tbl[idx].entity_id, entity_id, sizeof(tbl[idx].entity_id) - 1);
        tbl[idx].entity_id[sizeof(tbl[idx].entity_id) - 1] = '\0';
        *count_ptr = count + 1;
    }
    tbl[idx].active = !unavail;
    tbl[idx].on = !unavail && (strcmp(new_state, "off") != 0);
}

static void on_climate_changed(const char *entity_id, const char *new_state, void *user)
{
    (void)user;
    /* HA 的 climate domain 包含空调、冰箱（bing_xiang）、地暖等。
     * 只算空调：entity_id 含 "kong_tiao"（用户家空调命名规则）。 */
    if (!strstr(entity_id, "kong_tiao")) return;
    dev_update(s_climates, MAX_CLIMATES, &s_climate_count, entity_id, new_state);
}

static void on_light_changed(const char *entity_id, const char *new_state, void *user)
{
    (void)user;
    /* 排除非家用照明实体（基于用户 HA entity 清单 2026-05-23 校准）：
     * - 区域/全屋灯组（与组内成员重复计数）：light.<area>_deng_guang / light.deng_guang
     * - 鱼缸主灯 + 指示灯：light.hfjh_m100_9d3b_*
     * - 智能插座的指示灯：含 _indicator / _switch_status
     * - 遥控按钮背光：含 _button_backlight
     * - 玄关 Cuco 排插指示（_on 后缀难精确，按设备型号过滤） */
    if (strstr(entity_id, "deng_guang"))         return;
    if (strstr(entity_id, "hfjh_m100"))          return;
    if (strstr(entity_id, "oven"))               return;  /* 烤箱/蒸汽烤箱内部灯（设备指示） */
    if (strstr(entity_id, "_indicator"))         return;
    if (strstr(entity_id, "_switch_status"))     return;
    if (strstr(entity_id, "_button_backlight"))  return;
    if (strstr(entity_id, "cuco_cp5pro"))        return;
    dev_update(s_lights, MAX_LIGHTS, &s_light_count, entity_id, new_state);
}

/* LVGL 线程：每 1s 跑一次，拉缓存值更新 UI */
static void poll_ui_cb(lv_timer_t *t)
{
    (void)t;

    /* 时间 */
    time_t now = time(NULL);
    struct tm info;
    localtime_r(&now, &info);
    if (info.tm_year < 100) {
        lv_label_set_text(s_time_label, "--:--");
        lv_label_set_text(s_date_label, "");
    } else {
        char buf[8];
        snprintf(buf, sizeof(buf), "%02d:%02d", info.tm_hour, info.tm_min);
        lv_label_set_text(s_time_label, buf);
        char date_buf[32];
        snprintf(date_buf, sizeof(date_buf), "%s   %s%d日",
                 weekday_zh[info.tm_wday], month_zh[info.tm_mon], info.tm_mday);
        lv_label_set_text(s_date_label, date_buf);

        /* 农历 + 节气（节气当天才显示） */
        lunar_date_t ld;
        if (lunar_today(&ld)) {
            const char *term = lunar_solar_term_today();
            char lunar_buf[48];
            if (term) {
                snprintf(lunar_buf, sizeof(lunar_buf), "%s %s · %s",
                         lunar_month_name(ld.month, ld.is_leap),
                         lunar_day_name(ld.day), term);
            } else {
                snprintf(lunar_buf, sizeof(lunar_buf), "%s %s",
                         lunar_month_name(ld.month, ld.is_leap),
                         lunar_day_name(ld.day));
            }
            lv_label_set_text(s_lunar_label, lunar_buf);
        } else {
            lv_label_set_text(s_lunar_label, "");
        }
    }

    /* 天气状态 + 图标 + 图标颜色（state 决定 icon/color，hour 决定 sun/moon 变体） */
    const char *weather = ha_state_get(ENT_WEATHER);
    lv_label_set_text(s_weather_label, weather_zh(weather));
    int hour = (info.tm_year < 100) ? 12 : info.tm_hour;
    weather_visual_t wv = weather_visual_for(weather, hour);
    lv_label_set_text(s_weather_icon, wv.icon);
    lv_obj_set_style_text_color(s_weather_icon, wv.color, 0);

    /* 室内/室外行：每列独立 label，固定位置/宽度 + 居中对齐，数字变化不跳 */
    const char *in_t   = ha_state_get(ENT_IN_TEMP);
    const char *in_h   = ha_state_get(ENT_IN_HUM);
    const char *in_p   = ha_state_get(ENT_IN_PM25);
    const char *out_t  = ha_state_get(ENT_OUT_TEMP);
    const char *out_h  = ha_state_get(ENT_OUT_HUM);
    const char *out_p  = ha_state_get(ENT_OUT_PM25);

    /* 温度仍带 ° 保留单位，湿度和 PM 让左侧图标承担含义，纯数字 */
    lv_label_set_text_fmt(s_in_temp_val,  "%s°", in_t  ? in_t  : "--");
    lv_label_set_text_fmt(s_in_hum_val,   "%s",  in_h  ? in_h  : "--");
    lv_label_set_text_fmt(s_in_pm_val,    "%s",  in_p  ? in_p  : "--");
    lv_label_set_text_fmt(s_out_temp_val, "%s°", out_t ? out_t : "--");
    lv_label_set_text_fmt(s_out_hum_val,  "%s",  out_h ? out_h : "--");
    lv_label_set_text_fmt(s_out_pm_val,   "%s",  out_p ? out_p : "--");

    /* 温度阈值彩色：<16°C 冷蓝、16-28°C 舒适绿、>28°C 热红。icon + 数字同时变色。 */
    lv_color_t COL_COLD    = lv_color_hex(0x29B6F6);
    lv_color_t COL_COMFORT = lv_color_hex(0x66BB6A);
    lv_color_t COL_HOT     = lv_color_hex(0xFF5252);
    if (in_t) {
        int t = atoi(in_t);
        lv_color_t c = (t < 16) ? COL_COLD : (t > 28) ? COL_HOT : COL_COMFORT;
        lv_obj_set_style_text_color(s_in_temp_icon, c, 0);
        lv_obj_set_style_text_color(s_in_temp_val,  c, 0);
    }
    if (out_t) {
        int t = atoi(out_t);
        lv_color_t c = (t < 16) ? COL_COLD : (t > 28) ? COL_HOT : COL_COMFORT;
        lv_obj_set_style_text_color(s_out_temp_icon, c, 0);
        lv_obj_set_style_text_color(s_out_temp_val,  c, 0);
    }

    /* 湿度阈值彩色：<65% 舒适绿、>65% 潮湿蓝。icon + 数字同时变色。 */
    lv_color_t COL_WET = lv_color_hex(0x42A5F5);
    if (in_h) {
        int h = atoi(in_h);
        lv_color_t c = (h > 65) ? COL_WET : COL_COMFORT;
        lv_obj_set_style_text_color(s_in_hum_icon, c, 0);
        lv_obj_set_style_text_color(s_in_hum_val,  c, 0);
    }
    if (out_h) {
        int h = atoi(out_h);
        lv_color_t c = (h > 65) ? COL_WET : COL_COMFORT;
        lv_obj_set_style_text_color(s_out_hum_icon, c, 0);
        lv_obj_set_style_text_color(s_out_hum_val,  c, 0);
    }

    /* PM2.5 对比着色：低的鲜绿，高的鲜红 */
    if (out_p && in_p) {
        int op = atoi(out_p), ip = atoi(in_p);
        if (ip < op) {
            lv_obj_set_style_text_color(s_in_pm_val,  COLOR_GOOD, 0);
            lv_obj_set_style_text_color(s_out_pm_val, COLOR_BAD,  0);
        } else if (op < ip) {
            lv_obj_set_style_text_color(s_out_pm_val, COLOR_GOOD, 0);
            lv_obj_set_style_text_color(s_in_pm_val,  COLOR_BAD,  0);
        } else {
            lv_obj_set_style_text_color(s_in_pm_val,  ui_theme_color_text(), 0);
            lv_obj_set_style_text_color(s_out_pm_val, ui_theme_color_text(), 0);
        }
    }

    /* 设备行：active 实体才进 total，避开 unavailable 占名额。 */
    int light_total = 0, light_on = 0;
    for (int i = 0; i < s_light_count; ++i) {
        if (!s_lights[i].active) continue;
        light_total++;
        if (s_lights[i].on) light_on++;
    }
    int ac_total = 0, ac_on = 0;
    for (int i = 0; i < s_climate_count; ++i) {
        if (!s_climates[i].active) continue;
        ac_total++;
        if (s_climates[i].on) ac_on++;
    }
    lv_label_set_text_fmt(s_lights_count, "%d/%d", light_on, light_total);
    lv_label_set_text_fmt(s_ac_count,     "%d/%d", ac_on, ac_total);

    /* 喂 watchdog：每秒 LVGL 跑这里说明没卡 */
    watchdog_kick();
}

/* 创建带图标的 cell：内部一个图标 label（左锁）+ 一个值 label（右锁）。
 * cell 边界固定，图标位置永不动；数值长度变化只影响中间间距。
 * 返回值 label（供 poll_ui_cb 更新文字用）。
 * 若 icon_str==NULL，则只有一个值 label 居中（用于 prefix-only cell，但本页不用）。 */
/* 通过两个 out 指针返回 icon 和 value label。icon_out 允许 NULL（无图标 cell）。 */
static void make_cell(lv_obj_t *parent, int x, int y, int w,
                      const char *icon_str, lv_color_t icon_color,
                      const char *initial_value,
                      lv_obj_t **icon_out, lv_obj_t **val_out)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, w, 28);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *icon = NULL;
    if (icon_str) {
        icon = lv_label_create(c);
        lv_label_set_text(icon, icon_str);
        lv_obj_set_style_text_font(icon, FONT_ICON, 0);
        lv_obj_set_style_text_color(icon, icon_color, 0);
        lv_obj_align(icon, LV_ALIGN_LEFT_MID, 0, 0);
    }

    lv_obj_t *val = lv_label_create(c);
    lv_label_set_text(val, initial_value);
    lv_obj_set_style_text_font(val, FONT_DIGITS_MD, 0);
    lv_obj_set_style_text_color(val, ui_theme_color_text(), 0);
    lv_obj_align(val, icon_str ? LV_ALIGN_RIGHT_MID : LV_ALIGN_CENTER, 0, 0);

    if (icon_out) *icon_out = icon;
    if (val_out)  *val_out  = val;
}

/* prefix 单图标 cell（只有一个 icon 居中） */
static lv_obj_t *make_prefix_icon(lv_obj_t *parent, int x, int y, int w,
                                  const char *icon_str, lv_color_t color)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, w, 28);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *icon = lv_label_create(c);
    lv_label_set_text(icon, icon_str);
    lv_obj_set_style_text_font(icon, FONT_ICON, 0);
    lv_obj_set_style_text_color(icon, color, 0);
    lv_obj_center(icon);
    return icon;
}

static lv_obj_t *make_divider(lv_obj_t *parent, int y)
{
    lv_obj_t *d = lv_obj_create(parent);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, SCREEN_W - 80, 1);
    lv_obj_align(d, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_bg_color(d, ui_theme_color_divider(), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
    return d;
}

void page_home_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, ui_theme_color_bg(), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    /* 主时间 HH:MM 居中大字（每分钟才变，几乎不抖动） */
    s_time_label = lv_label_create(parent);
    lv_label_set_text(s_time_label, "--:--");
    lv_obj_set_style_text_font(s_time_label, FONT_DIGITS_LG, 0);
    lv_obj_set_style_text_color(s_time_label, ui_theme_color_text(), 0);
    lv_obj_align(s_time_label, LV_ALIGN_TOP_MID, 0, 36);

    /* 周几 + 公历月日 — 中文 */
    s_date_label = lv_label_create(parent);
    lv_label_set_text(s_date_label, "");
    lv_obj_set_style_text_font(s_date_label, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(s_date_label, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(s_date_label, ui_theme_color_text_sub(), 0);
    lv_obj_align(s_date_label, LV_ALIGN_TOP_MID, 0, 108);

    /* 农历日 + 节气 — 比公历日小一号、颜色更弱 */
    s_lunar_label = lv_label_create(parent);
    lv_label_set_text(s_lunar_label, "");
    lv_obj_set_style_text_font(s_lunar_label, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(s_lunar_label, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(s_lunar_label, ui_theme_color_text_sub(), 0);
    lv_obj_set_style_opa(s_lunar_label, LV_OPA_70, 0);
    lv_obj_align(s_lunar_label, LV_ALIGN_TOP_MID, 0, 130);

    make_divider(parent, 156);

    /* 天气行：[icon] [状态文字] 居中。用 flex 容器自动包整体后居中。 */
    lv_obj_t *wrow = lv_obj_create(parent);
    lv_obj_remove_style_all(wrow);
    lv_obj_set_size(wrow, LV_SIZE_CONTENT, 28);
    lv_obj_align(wrow, LV_ALIGN_TOP_MID, 0, 164);
    lv_obj_set_style_bg_opa(wrow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(wrow, 0, 0);
    lv_obj_set_style_pad_column(wrow, 8, 0);
    lv_obj_remove_flag(wrow, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(wrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wrow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_weather_icon = lv_label_create(wrow);
    lv_label_set_text(s_weather_icon, ICON_CLOUD);
    lv_obj_set_style_text_font(s_weather_icon, FONT_ICON, 0);
    lv_obj_set_style_text_color(s_weather_icon, ui_theme_color_text(), 0);

    s_weather_label = lv_label_create(wrow);
    lv_label_set_text(s_weather_label, "--");
    lv_obj_set_style_text_font(s_weather_label, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(s_weather_label, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_text_color(s_weather_label, ui_theme_color_text(), 0);

    /* IN 行：房子=驼色 ACCENT；温度计=暖橙；水滴=蓝；风=浅蓝灰。 */
    lv_color_t col_house  = COLOR_ACCENT;                       /* 室内 — 驼色温暖 */
    lv_color_t col_tree   = lv_color_hex(0x7CB342);             /* 室外 — 绿 */
    lv_color_t col_temp   = lv_color_hex(0xFF8A65);             /* 温度 — 暖橙红 */
    lv_color_t col_drop   = lv_color_hex(0x29B6F6);             /* 湿度 — 蓝 */
    lv_color_t col_wind   = lv_color_hex(0x90CAF9);             /* 颗粒 — 浅蓝灰 */

    s_in_prefix = make_prefix_icon(parent, COL_PREFIX_X, 196, COL_PREFIX_W, ICON_HOUSE, col_house);
    make_cell(parent, COL_TEMP_X, 196, COL_TEMP_W, ICON_THERMOMETER,     col_temp, "--°",
              &s_in_temp_icon, &s_in_temp_val);
    make_cell(parent, COL_HUM_X,  196, COL_HUM_W,  ICON_DROP,            col_drop, "--",
              &s_in_hum_icon,  &s_in_hum_val);
    make_cell(parent, COL_PM_X,   196, COL_PM_W,   ICON_WIND,            col_wind, "--",
              &s_in_pm_icon,   &s_in_pm_val);

    s_out_prefix = make_prefix_icon(parent, COL_PREFIX_X, 226, COL_PREFIX_W, ICON_TREE, col_tree);
    make_cell(parent, COL_TEMP_X, 226, COL_TEMP_W, ICON_THERMOMETER_SUN, col_temp, "--°",
              &s_out_temp_icon, &s_out_temp_val);
    make_cell(parent, COL_HUM_X,  226, COL_HUM_W,  ICON_DROP,            col_drop, "--",
              &s_out_hum_icon,  &s_out_hum_val);
    make_cell(parent, COL_PM_X,   226, COL_PM_W,   ICON_WIND,            col_wind, "--",
              &s_out_pm_icon,   &s_out_pm_val);

    make_divider(parent, 264);

    /* 设备行：[💡 N/N]  [❄ N/N] 居中。两组 icon+count，组间用 spacer 拉开 */
    lv_obj_t *drow = lv_obj_create(parent);
    lv_obj_remove_style_all(drow);
    lv_obj_set_size(drow, LV_SIZE_CONTENT, 28);
    lv_obj_align(drow, LV_ALIGN_TOP_MID, 0, 288);
    lv_obj_set_style_bg_opa(drow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(drow, 0, 0);
    lv_obj_set_style_pad_column(drow, 8, 0);
    lv_obj_remove_flag(drow, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(drow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(drow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *bulb = lv_label_create(drow);
    lv_label_set_text(bulb, ICON_LIGHTBULB);
    lv_obj_set_style_text_font(bulb, FONT_ICON, 0);
    lv_obj_set_style_text_color(bulb, lv_color_hex(0xFFC107), 0);   /* 暖琥珀 */

    s_lights_count = lv_label_create(drow);
    lv_label_set_text(s_lights_count, "0/0");
    lv_obj_set_style_text_font(s_lights_count, FONT_DIGITS_MD, 0);
    lv_obj_set_style_text_color(s_lights_count, ui_theme_color_text(), 0);

    /* 拉开两组的间距 */
    lv_obj_t *spacer = lv_obj_create(drow);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, 24, 1);
    lv_obj_set_style_bg_opa(spacer, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(spacer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *snow = lv_label_create(drow);
    lv_label_set_text(snow, ICON_SNOWFLAKE);
    lv_obj_set_style_text_font(snow, FONT_ICON, 0);
    lv_obj_set_style_text_color(snow, lv_color_hex(0x4FC3F7), 0);   /* 冷蓝 */

    s_ac_count = lv_label_create(drow);
    lv_label_set_text(s_ac_count, "0/0");
    lv_obj_set_style_text_font(s_ac_count, FONT_DIGITS_MD, 0);
    lv_obj_set_style_text_color(s_ac_count, ui_theme_color_text(), 0);

    /* 注册 watch：精确 watch 不传 callback（只缓存，让 timer 拉），
     * climate/light prefix watch 用 callback 维护设备表（callback 只写内存，零 LVGL） */
    ha_state_watch(ENT_WEATHER,  NULL, NULL);
    ha_state_watch(ENT_IN_TEMP,  NULL, NULL);
    ha_state_watch(ENT_IN_HUM,   NULL, NULL);
    ha_state_watch(ENT_IN_PM25,  NULL, NULL);
    ha_state_watch(ENT_OUT_TEMP, NULL, NULL);
    ha_state_watch(ENT_OUT_HUM,  NULL, NULL);
    ha_state_watch(ENT_OUT_PM25, NULL, NULL);
    ha_state_watch_prefix(PREFIX_CLIMATE, on_climate_changed, NULL);
    ha_state_watch_prefix(PREFIX_LIGHT,   on_light_changed,   NULL);

    /* UI 轮询 timer：每 1s 跑一次（足够时间精度，CPU 开销可忽略） */
    lv_timer_t *t = lv_timer_create(poll_ui_cb, 1000, NULL);
    lv_timer_ready(t);

    ESP_LOGI(TAG, "Home page created (iOS-lock style, timer-polled)");
}
