/*
 * ui_theme.c
 */

#include "ui_theme.h"

static ui_theme_mode_t s_mode = UI_THEME_LIGHT;

void ui_theme_set(ui_theme_mode_t mode)
{
    s_mode = mode;
}

ui_theme_mode_t ui_theme_get(void)
{
    return s_mode;
}

lv_color_t ui_theme_color_bg(void)
{
    return s_mode == UI_THEME_LIGHT ? COLOR_BG_LIGHT : COLOR_BG_DARK;
}

lv_color_t ui_theme_color_card(void)
{
    return s_mode == UI_THEME_LIGHT ? COLOR_CARD_LIGHT : COLOR_CARD_DARK;
}

lv_color_t ui_theme_color_text(void)
{
    return s_mode == UI_THEME_LIGHT ? COLOR_TEXT_LIGHT : COLOR_TEXT_DARK;
}

lv_color_t ui_theme_color_text_sub(void)
{
    return s_mode == UI_THEME_LIGHT ? COLOR_TEXT_SUB_LIGHT : COLOR_TEXT_SUB_DARK;
}

lv_color_t ui_theme_color_divider(void)
{
    return s_mode == UI_THEME_LIGHT ? COLOR_DIVIDER_LIGHT : COLOR_DIVIDER_DARK;
}
