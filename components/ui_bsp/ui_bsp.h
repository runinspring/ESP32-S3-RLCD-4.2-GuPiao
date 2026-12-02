#pragma once

#include <stdbool.h>
#include <string.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 自定义字体（由 lv_font_conv 生成） */
LV_FONT_DECLARE(ui_font_time);
LV_FONT_DECLARE(ui_font_title);
LV_FONT_DECLARE(ui_font_text);
LV_FONT_DECLARE(ui_font_small);
LV_FONT_DECLARE(ui_font_price);
LV_FONT_DECLARE(ui_font_chg);
LV_FONT_DECLARE(ui_font_idx);
LV_FONT_DECLARE(ui_font_pct);
LV_FONT_DECLARE(ui_font_head);
LV_FONT_DECLARE(ui_font_tiny);
LV_FONT_DECLARE(ui_font_unit);

/// <summary>创建一块黑色实心分隔线</summary>
static inline lv_obj_t *ui_line_create(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *line = lv_obj_create(parent);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, w, h);
    lv_obj_set_pos(line, x, y);
    lv_obj_set_style_bg_color(line, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_clear_flag(line, LV_OBJ_FLAG_SCROLLABLE);
    return line;
}

/// <summary>创建指定字体、宽度与对齐方式的文本标签</summary>
static inline lv_obj_t *ui_label_create(lv_obj_t *parent, const lv_font_t *font, int x, int y,
                                        int w, lv_text_align_t align)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_text_color(lbl, lv_color_black(), 0);
    lv_obj_set_style_text_align(lbl, align, 0);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(lbl, w);
    lv_obj_set_pos(lbl, x, y);
    lv_label_set_text(lbl, "");
    return lbl;
}

/* ---------------------------- 主界面 ---------------------------- */

/// <summary>创建主界面</summary>
void UI_MainCreate(void);

/// <summary>显示主界面</summary>
void UI_MainShow(void);

/// <summary>刷新时间，valid 为 false 时显示 --:--</summary>
void UI_MainSetTime(bool valid, int hour, int minute);

/// <summary>刷新日期与星期，valid 为 false 时显示占位</summary>
void UI_MainSetDate(bool valid, int year, int month, int day, int wday);

/// <summary>刷新温湿度，valid 为 false 时显示 --</summary>
void UI_MainSetTempHumi(bool valid, float temp, float humi);

/// <summary>刷新状态栏 WiFi 信号格：不显示名称，已连接按 bars(0~4) 填充，未连接显示空心图标</summary>
void UI_MainSetWifi(bool connected, int bars);

/// <summary>刷新状态栏电量百分比（左上角 WiFi 图标右侧）</summary>
void UI_MainSetBattery(uint8_t percent);

/* 股票区（最多 8 行） */

/// <summary>设置要显示的股票行数（0 显示空状态），会重新排布行位置</summary>
void UI_MainSetStockCount(int count);

/// <summary>刷新第 index 行股票：涨跌幅十六号字，上涨前加 ▲，涨跌额与最新价上下两行</summary>
void UI_MainSetStockRow(int index, const char *name, const char *code, const char *price,
                        const char *amt, const char *chg, bool up);

/// <summary>刷新左下角第 index 只指数：名称 + 涨跌幅 + 点位 + 带外框的分时折线与昨收基准线（ys 为 0~255 纵坐标）</summary>
void UI_MainSetIndex(int index, const char *name, const char *price, const char *chg,
                     const uint8_t *ys, int count, bool base_valid, uint8_t base_y);

/* ---------------------------- 设置页 ---------------------------- */

/// <summary>创建设置页（含二维码）</summary>
void UI_SetupCreate(void);

/// <summary>显示设置页</summary>
void UI_SetupShow(void);

/// <summary>设置页是否正在显示</summary>
bool UI_SetupIsShown(void);

/// <summary>刷新热点信息框的三行内容</summary>
void UI_SetupSetInfo(const char *line1, const char *line2, const char *line3);

/// <summary>设置右上角模式文字（热点模式 / 局域网模式）</summary>
void UI_SetupSetMode(const char *mode_text);

/// <summary>更新二维码内容</summary>
void UI_SetupSetQr(const char *text);

/// <summary>刷新状态框的主文案与副文案</summary>
void UI_SetupSetStatus(const char *main_text, const char *sub_text);

#ifdef __cplusplus
}
#endif
