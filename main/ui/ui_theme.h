/*
 * ui_theme.h — 统一设计 token
 *
 * 风格：iOS 26 Liquid Glass × Cassina 意式轻奢
 * 屏幕：480×480
 *
 * 所有 UI 代码都从这里读颜色/字体/间距/动画时长，
 * 改主题只动这一个文件。
 */

#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ===== 颜色 — 浅色模式（白天默认） ===== */
#define COLOR_BG_LIGHT          lv_color_hex(0xF8F5F0)  /* 暖米白 */
#define COLOR_CARD_LIGHT        lv_color_hex(0xFFFFFF)  /* 卡片白 */
#define COLOR_TEXT_LIGHT        lv_color_hex(0x2A2620)  /* 暖炭黑 */
#define COLOR_TEXT_SUB_LIGHT    lv_color_hex(0x8A7F73)  /* 暖灰 */
#define COLOR_DIVIDER_LIGHT     lv_color_hex(0xE8E2DA)  /* 浅分隔 */

/* ===== 颜色 — 深色模式（夜间自动切换） ===== */
#define COLOR_BG_DARK           lv_color_hex(0x1C1A17)  /* 暖黑 */
#define COLOR_CARD_DARK         lv_color_hex(0x25221E)  /* 深卡片 */
#define COLOR_TEXT_DARK         lv_color_hex(0xF0EBE3)  /* 暖白 */
#define COLOR_TEXT_SUB_DARK     lv_color_hex(0x8E847A)  /* 暖灰 */
#define COLOR_DIVIDER_DARK      lv_color_hex(0x33302B)  /* 深分隔 */

/* ===== 强调色（两种模式通用） ===== */
#define COLOR_ACCENT            lv_color_hex(0xC4A57B)  /* 驼色 Cassina */
#define COLOR_SAGE              lv_color_hex(0xB8C9B0)  /* 柔雾绿 */
#define COLOR_TERRACOTTA        lv_color_hex(0xD4A89C)  /* 赤陶 */
#define COLOR_OLIVE             lv_color_hex(0xA8B89A)  /* 橄榄绿 */

/* ===== 圆角 ===== */
#define RADIUS_CARD             16
#define RADIUS_BUTTON           12
#define RADIUS_PILL             999

/* ===== 间距（基于 4px 网格） ===== */
#define SPACING_XS              4
#define SPACING_SM              8
#define SPACING_MD              16
#define SPACING_LG              24
#define SPACING_XL              32

/* ===== 动画时长 ===== */
#define ANIM_FAST_MS            150
#define ANIM_NORMAL_MS          280
#define ANIM_SLOW_MS            500

/* ===== 字体（Phase 1 用 Montserrat 占位，后期换思源黑体子集化） ===== */
#define FONT_DISPLAY            &lv_font_montserrat_48   /* iOS 锁屏风时间 */
#define FONT_HUGE               &lv_font_montserrat_28
#define FONT_TITLE              &lv_font_montserrat_28
#define FONT_BODY               &lv_font_montserrat_20
#define FONT_SMALL              &lv_font_montserrat_16

/* ===== 图标字体（Phosphor Regular 子集，24px BPP4，~16KB） =====
 * lv_font_conv 生成于 main/ui/fonts/lv_font_icons_24.c
 * 用法：lv_obj_set_style_text_font(label, FONT_ICON, 0);
 *      lv_label_set_text(label, ICON_LOCK);
 * 旁边跟文字时建议用两个 label，文字字体 FONT_BODY / 小字 FONT_SMALL。 */
extern const lv_font_t lv_font_icons_24;
#define FONT_ICON               &lv_font_icons_24

/* ===== 中文字体（Noto Sans CJK SC Regular 子集，20px BPP8） =====
 * GB2312 完整（L1+L2 共 6763 字）+ ASCII + 常用标点 + 全角空格，共 6884 字形。
 * BPP8 = 256 级灰度抗锯齿（相当于桌面 ClearType / FreeType 渲染），边缘平滑度
 * 远高于 BPP4 的 16 级。Adobe + Google 联合设计 Source Han Sans = Noto CJK，
 * 是亚洲语支持最完整的开源字体（中日韩越四语共字形）。
 * 字重 Regular（之前 Light 偏细），字号 20px 比 22 紧凑。
 * 生成于 main/ui/fonts/lv_font_cjk_20.c，占 flash 约 2.3 MB。
 * 用法：含中文的 label 用 FONT_CJK；纯数字（时间/PM2.5 等）继续用 Montserrat 系列。 */
extern const lv_font_t lv_font_cjk_20;
#define FONT_CJK                &lv_font_cjk_20

/* 16 px BPP4 — 给副信息（艺术家、二级标签等）用；约 750 KB */
extern const lv_font_t lv_font_cjk_16;
#define FONT_CJK_SMALL          &lv_font_cjk_16

/* ===== 等宽数字字体（JetBrains Mono Regular 子集，ASCII + °） =====
 * 解决比例字体下 "1" 比 "9" 窄导致变化时左右抖动的问题。
 * 所有显示数字的 label（时间/温湿度/PM/计数/音量/播放进度）都用这个，整齐对齐。
 * 三个尺寸共约 ~50KB flash。 */
extern const lv_font_t lv_font_mono_48;
extern const lv_font_t lv_font_mono_20;
extern const lv_font_t lv_font_mono_16;
#define FONT_DIGITS_LG          &lv_font_mono_48     /* 时间 HH:MM */
#define FONT_DIGITS_MD          &lv_font_mono_20     /* 温度/湿度/PM/计数/音量 */
#define FONT_DIGITS_SM          &lv_font_mono_16     /* 音乐播放进度 */

/* ===== 字间距 =====
 * 中文字间距 +2 像素让字与字之间不挤。
 * 用法：lv_obj_set_style_text_letter_space(label, CJK_LETTER_SPACE, 0); */
#define CJK_LETTER_SPACE        2

/* UTF-8 编码的图标字符（Phosphor PUA codepoints） */
#define ICON_LOCK               "\xEE\x8B\xBA"   /* U+E2FA */
#define ICON_LOCK_OPEN          "\xEE\x8C\x86"   /* U+E306 */
#define ICON_THERMOMETER        "\xEE\x97\x86"   /* U+E5C6 */
#define ICON_THERMOMETER_SUN    "\xEE\x97\x8C"   /* U+E5CC thermometer-simple（用作室外温度） */
#define ICON_DROP               "\xEE\x88\x90"   /* U+E210 水滴 — 湿度 */
#define ICON_WIND               "\xEE\x97\x92"   /* U+E5D2 风 — PM2.5 */
#define ICON_HOUSE              "\xEE\x8B\x82"   /* U+E2C2 室内 */
#define ICON_TREE               "\xEE\x9B\x9C"   /* U+E6DC tree-evergreen — 室外 */
#define ICON_SHUFFLE            "\xEE\x90\xA2"   /* U+E422 */
#define ICON_LIGHTBULB          "\xEE\x8B\x9C"   /* U+E2DC — 灯光计数 */
#define ICON_SNOWFLAKE          "\xEE\x96\xAA"   /* U+E5AA — 空调计数 */
/* 天气状态 → 图标 */
#define ICON_SUN                "\xEE\x91\xB2"   /* U+E472 — sunny */
#define ICON_MOON               "\xEE\x8C\xB0"   /* U+E330 — clear-night */
#define ICON_CLOUD              "\xEE\x86\xAA"   /* U+E1AA — cloudy */
#define ICON_CLOUD_SUN          "\xEE\x95\x80"   /* U+E540 — partlycloudy 白天 */
#define ICON_CLOUD_MOON         "\xEE\x94\xBE"   /* U+E53E — partlycloudy 夜间 */
#define ICON_CLOUD_RAIN         "\xEE\x86\xB4"   /* U+E1B4 — rainy/pouring */
#define ICON_CLOUD_SNOW         "\xEE\x86\xB8"   /* U+E1B8 — snowy */
#define ICON_CLOUD_FOG          "\xEE\x94\xBC"   /* U+E53C — fog */
#define ICON_LIGHTNING          "\xEE\x8B\x9E"   /* U+E2DE — lightning */
/* 场景磁贴用 */
#define ICON_MOON_STARS         "\xEE\x96\x8E"   /* U+E58E — 睡眠 / 关灯 */
#define ICON_POWER              "\xEE\x8F\x9A"   /* U+E3DA — 关空调 */
#define ICON_COUCH              "\xEE\x9F\xB6"   /* U+E7F6 — 会客 */
#define ICON_FILM_SLATE         "\xEE\xA3\x82"   /* U+E8C2 — 观影 */
#define ICON_FIRE               "\xEE\x89\x82"   /* U+E242 — 温馨 */
#define ICON_CONFETTI           "\xEE\xA0\x9A"   /* U+E81A — 会客（派对/彩炮） */

/* ===== 布局尺寸 ===== */
#define SCREEN_W                480
#define SCREEN_H                480
#define BOTTOM_BAR_H            72     /* 底部导航高度 */
#define TOP_BAR_H               24     /* 顶部状态栏 */
#define CONTENT_H               (SCREEN_H - BOTTOM_BAR_H - TOP_BAR_H)

/* ===== 当前主题（运行时切换深浅模式时用） ===== */
typedef enum {
    UI_THEME_LIGHT = 0,
    UI_THEME_DARK
} ui_theme_mode_t;

/* 当前主题访问器 */
void ui_theme_set(ui_theme_mode_t mode);
ui_theme_mode_t ui_theme_get(void);

/* 返回当前模式对应的颜色 */
lv_color_t ui_theme_color_bg(void);
lv_color_t ui_theme_color_card(void);
lv_color_t ui_theme_color_text(void);
lv_color_t ui_theme_color_text_sub(void);
lv_color_t ui_theme_color_divider(void);

#ifdef __cplusplus
}
#endif
