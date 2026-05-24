/*
 * page_wifi_setup.c
 *
 * Phase 1.4：配网时的全屏引导页。
 * 显示：连接到 SmartDoor-XXXX → 浏览器访问 192.168.4.1
 *
 * 配网完成后，HTTP 服务器会触发 esp_restart()，重启后走 STA 路径，
 * 这个屏幕不会再被创建。
 */

#include "page_wifi_setup.h"
#include "ui_theme.h"
#include <stdio.h>

void page_wifi_setup_create(const char *ap_ssid)
{
    lv_obj_t *scr = lv_screen_active();

    /* 全屏背景 */
    lv_obj_set_style_bg_color(scr, ui_theme_color_bg(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);

    /* 中央卡片容器 */
    lv_obj_t *card = lv_obj_create(scr);
    lv_obj_set_size(card, 400, 380);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(card, ui_theme_color_card(), 0);
    lv_obj_set_style_radius(card, RADIUS_CARD, 0);
    lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_20, 0);
    lv_obj_set_style_shadow_width(card, 24, 0);
    lv_obj_set_style_pad_all(card, SPACING_LG, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    /* 标题 */
    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, "Wi-Fi 配网");
    lv_obj_set_style_text_color(title, COLOR_ACCENT, 0);
    lv_obj_set_style_text_font(title, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(title, CJK_LETTER_SPACE, 0);

    /* 副标题 */
    lv_obj_t *sub = lv_label_create(card);
    lv_label_set_text(sub, "按以下步骤操作：");
    lv_obj_set_style_text_color(sub, ui_theme_color_text_sub(), 0);
    lv_obj_set_style_text_font(sub, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(sub, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_pad_top(sub, SPACING_SM, 0);

    /* 步骤 1：连 AP */
    lv_obj_t *step1 = lv_label_create(card);
    char buf1[80];
    snprintf(buf1, sizeof(buf1), "1. 连接 Wi-Fi  %s", ap_ssid ? ap_ssid : "SmartDoor-XXXX");
    lv_label_set_text(step1, buf1);
    lv_obj_set_style_text_color(step1, ui_theme_color_text(), 0);
    lv_obj_set_style_text_font(step1, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(step1, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_pad_top(step1, SPACING_LG, 0);

    /* 步骤 2：开浏览器 */
    lv_obj_t *step2 = lv_label_create(card);
    lv_label_set_text(step2, "2. 浏览器打开 192.168.4.1");
    lv_obj_set_style_text_color(step2, ui_theme_color_text(), 0);
    lv_obj_set_style_text_font(step2, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(step2, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_pad_top(step2, SPACING_SM, 0);

    /* 步骤 3：填表单 */
    lv_obj_t *step3 = lv_label_create(card);
    lv_label_set_text(step3, "3. 输入家庭 Wi-Fi 密码");
    lv_obj_set_style_text_color(step3, ui_theme_color_text(), 0);
    lv_obj_set_style_text_font(step3, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(step3, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_pad_top(step3, SPACING_SM, 0);

    /* 底部提示 */
    lv_obj_t *foot = lv_label_create(card);
    lv_label_set_text(foot, "完成后面板自动重启");
    lv_obj_set_style_text_color(foot, ui_theme_color_text_sub(), 0);
    lv_obj_set_style_text_font(foot, FONT_CJK, 0);
    lv_obj_set_style_text_letter_space(foot, CJK_LETTER_SPACE, 0);
    lv_obj_set_style_pad_top(foot, SPACING_LG, 0);
}
