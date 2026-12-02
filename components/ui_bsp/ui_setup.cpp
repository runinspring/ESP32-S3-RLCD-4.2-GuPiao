#include <stdio.h>
#include <string.h>
#include "ui_bsp.h"

static lv_obj_t *s_scr        = NULL;
static lv_obj_t *s_lbl_mode   = NULL;
static lv_obj_t *s_lbl_info[3] = {NULL, NULL, NULL};
static lv_obj_t *s_lbl_main   = NULL;
static lv_obj_t *s_lbl_sub    = NULL;
static lv_obj_t *s_qr         = NULL;

static char s_cache_qr[48]        = {0};
static char s_cache_main[64]      = {0};
static char s_cache_sub[64]       = {0};
static char s_cache_info[3][64]   = {{0}, {0}, {0}};
static char s_cache_mode[24]      = {0};

void UI_SetupCreate(void)
{
    memset(s_cache_qr, 0, sizeof(s_cache_qr));
    memset(s_cache_main, 0, sizeof(s_cache_main));
    memset(s_cache_sub, 0, sizeof(s_cache_sub));
    memset(s_cache_info, 0, sizeof(s_cache_info));
    memset(s_cache_mode, 0, sizeof(s_cache_mode));

    s_scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(s_scr);
    lv_obj_set_style_bg_color(s_scr, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    /* 标题栏 */
    lv_obj_t *title = ui_label_create(s_scr, &ui_font_title, 10, 3, 200, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(title, "网络设置");
    s_lbl_mode = ui_label_create(s_scr, &ui_font_small, 210, 10, 182, LV_TEXT_ALIGN_RIGHT);
    ui_line_create(s_scr, 0, 31, 400, 1);

    /* 二维码（含白色留白，便于手机识别） */
    s_qr = lv_qrcode_create(s_scr, 138, lv_color_black(), lv_color_white());
    lv_obj_set_pos(s_qr, 10, 36);
    lv_obj_set_style_border_width(s_qr, 0, 0);

    lv_obj_t *cap = ui_label_create(s_scr, &ui_font_small, 0, 184, 158, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(cap, "手机扫码配置");

    /* 右上：热点信息框 */
    lv_obj_t *box_info = lv_obj_create(s_scr);
    lv_obj_remove_style_all(box_info);
    lv_obj_set_size(box_info, 234, 68);
    lv_obj_set_pos(box_info, 156, 36);
    lv_obj_set_style_border_color(box_info, lv_color_black(), 0);
    lv_obj_set_style_border_width(box_info, 1, 0);
    lv_obj_set_style_bg_opa(box_info, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(box_info, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < 3; i++) {
        s_lbl_info[i] = ui_label_create(box_info, &ui_font_small, 8, 5 + i * 20, 218, LV_TEXT_ALIGN_LEFT);
        lv_label_set_text(s_lbl_info[i], "");
    }

    /* 右下：状态框 */
    lv_obj_t *box_status = lv_obj_create(s_scr);
    lv_obj_remove_style_all(box_status);
    lv_obj_set_size(box_status, 234, 158);
    lv_obj_set_pos(box_status, 156, 110);
    lv_obj_set_style_border_color(box_status, lv_color_black(), 0);
    lv_obj_set_style_border_width(box_status, 1, 0);
    lv_obj_set_style_bg_opa(box_status, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(box_status, LV_OBJ_FLAG_SCROLLABLE);

    s_lbl_main = ui_label_create(box_status, &ui_font_text, 0, 44, 234, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(s_lbl_main, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(s_lbl_main, 52);

    s_lbl_sub = ui_label_create(box_status, &ui_font_small, 0, 104, 234, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(s_lbl_sub, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(s_lbl_sub, 40);

    /* 底部提示 */
    lv_obj_t *hint = ui_label_create(s_scr, &ui_font_small, 0, 281, 400, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(hint, "再按 KEY 返回主界面");
}

void UI_SetupShow(void)
{
    if (s_scr) {
        lv_scr_load(s_scr);
    }
}

bool UI_SetupIsShown(void)
{
    return s_scr != NULL && lv_scr_act() == s_scr;
}

void UI_SetupSetInfo(const char *line1, const char *line2, const char *line3)
{
    const char *lines[3] = {line1, line2, line3};
    for (int i = 0; i < 3; i++) {
        const char *text = lines[i] ? lines[i] : "";
        if (strcmp(text, s_cache_info[i]) == 0) {
            continue;
        }
        strncpy(s_cache_info[i], text, sizeof(s_cache_info[i]) - 1);
        if (s_lbl_info[i]) {
            lv_label_set_text(s_lbl_info[i], text);
        }
    }
}

void UI_SetupSetMode(const char *mode_text)
{
    const char *text = mode_text ? mode_text : "";
    if (strcmp(text, s_cache_mode) == 0) {
        return;
    }
    strncpy(s_cache_mode, text, sizeof(s_cache_mode) - 1);
    if (s_lbl_mode) {
        lv_label_set_text(s_lbl_mode, text);
    }
}

void UI_SetupSetQr(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }
    if (strcmp(text, s_cache_qr) == 0) {
        return;
    }
    strncpy(s_cache_qr, text, sizeof(s_cache_qr) - 1);
    if (s_qr) {
        lv_qrcode_update(s_qr, text, strlen(text));
    }
}

void UI_SetupSetStatus(const char *main_text, const char *sub_text)
{
    const char *m = main_text ? main_text : "";
    const char *s = sub_text ? sub_text : "";

    if (strcmp(m, s_cache_main) != 0) {
        strncpy(s_cache_main, m, sizeof(s_cache_main) - 1);
        if (s_lbl_main) {
            lv_label_set_text(s_lbl_main, m);
        }
    }
    if (strcmp(s, s_cache_sub) != 0) {
        strncpy(s_cache_sub, s, sizeof(s_cache_sub) - 1);
        if (s_lbl_sub) {
            lv_label_set_text(s_lbl_sub, s);
        }
    }
}
