#include <stdio.h>
#include <string.h>
#include "ui_bsp.h"

/* 主界面坐标：无顶部分隔线，左 166px 显示时间日期温湿度，右 233px 从顶部开始显示股票 */
#define MAIN_W          400
#define MAIN_H          300
#define LEFT_W          166
#define STOCK_ROWS      8
#define STOCK_TOP       16
#define STOCK_X         176
#define STOCK_NAME_W    70
#define STOCK_CHG_X     246
#define STOCK_CHG_W     76
#define STOCK_RIGHT_X   322
#define STOCK_RIGHT_W   69

/* 左下角指数区：名称 + 涨跌幅 + 点位，下方为带 1px 外框的分时折线 */
#define IDX_MAX         2
#define IDX_PTS         241
#define IDX_TOTAL_MIN   240
#define IDX_Y0          160
#define IDX_H           68
#define IDX_NAME_X      8
#define IDX_NAME_W      32
#define IDX_CHG_X       40
#define IDX_CHG_W       56
#define IDX_PRICE_X     88
#define IDX_PRICE_W     70
#define IDX_FRAME_X     9
#define IDX_FRAME_Y     19
#define IDX_FRAME_W     150
#define IDX_FRAME_H     47
#define IDX_CHART_W     148
#define IDX_CHART_H     45

static lv_obj_t *s_scr          = NULL;
static lv_obj_t *s_wifi_bars[4] = {NULL, NULL, NULL, NULL};
static lv_obj_t *s_lbl_battery  = NULL;
static lv_obj_t *s_lbl_time     = NULL;
static lv_obj_t *s_lbl_date     = NULL;
static lv_obj_t *s_lbl_week     = NULL;
static lv_obj_t *s_lbl_temp     = NULL;
static lv_obj_t *s_unit_temp    = NULL;
static lv_obj_t *s_lbl_humi     = NULL;
static lv_obj_t *s_unit_humi    = NULL;
static lv_obj_t *s_lbl_stock_empty = NULL;

/// <summary>一只指数在左下角对应的控件</summary>
typedef struct {
    lv_obj_t *name;
    lv_obj_t *chg;
    lv_obj_t *price;
    lv_obj_t *base;
    lv_obj_t *line;
} index_ui_t;

static index_ui_t  s_idx[IDX_MAX];
static lv_point_t  s_idx_pts[IDX_MAX][IDX_PTS];
static lv_point_t  s_idx_base_pts[IDX_MAX][2];
static char        s_cache_idx_name[IDX_MAX][24] = {{0}};
static char        s_cache_idx_chg[IDX_MAX][16]  = {{0}};
static char        s_cache_idx_price[IDX_MAX][16] = {{0}};
static uint16_t    s_cache_idx_sum[IDX_MAX];
static int         s_cache_idx_base[IDX_MAX];

/// <summary>一行股票对应的控件</summary>
typedef struct {
    lv_obj_t *name;
    lv_obj_t *code;
    lv_obj_t *chg;
    lv_obj_t *amt;
    lv_obj_t *price;
} stock_row_ui_t;

static stock_row_ui_t s_rows[STOCK_ROWS];
static int            s_stock_count = -1;

static char s_cache_time[12]  = {0};
static char s_cache_date[20]  = {0};
static char s_cache_week[12]  = {0};
static char s_cache_temp[12]  = {0};
static char s_cache_humi[12]  = {0};
static char s_cache_row_name[STOCK_ROWS][24]  = {{0}};
static char s_cache_row_code[STOCK_ROWS][16]  = {{0}};
static char s_cache_row_price[STOCK_ROWS][16] = {{0}};
static char s_cache_row_amt[STOCK_ROWS][16]   = {{0}};
static char s_cache_row_chg[STOCK_ROWS][16]   = {{0}};

static const char *WEEK_CN[] = {"日", "一", "二", "三", "四", "五", "六"};

/* 状态栏 WiFi 信号格：高度 3/5/7/9，底部对齐 */
static const int BAR_H[4] = {3, 5, 7, 9};

/* 状态栏电量：电池外框 + 右侧触点，高度与信号格接近，百分比数字居中在框内 */
#define BAT_X           30
#define BAT_Y           7
#define BAT_W           26
#define BAT_H           11
#define BAT_CAP_W       2
#define BAT_CAP_H       5

/// <summary>显示 / 隐藏控件</summary>
static void set_shown(lv_obj_t *obj, bool shown)
{
    if (obj == NULL) {
        return;
    }
    if (shown) {
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

/// <summary>信号格填充（实心）或空心样式</summary>
static void wifi_bar_fill(lv_obj_t *obj, bool filled)
{
    if (obj == NULL) {
        return;
    }
    lv_obj_set_style_bg_opa(obj, filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, filled ? 0 : 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_black(), 0);
}

/// <summary>计算文本像素宽度</summary>
static int text_width(const char *text, const lv_font_t *font)
{
    lv_point_t size;
    lv_txt_get_size(&size, text ? text : "", font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

/// <summary>把「数值 + 小号单位」视为整体居中放到单元格内，单位紧贴数值右侧</summary>
static void place_value(lv_obj_t *num, lv_obj_t *unit, int cell_x, int cell_w, int y)
{
    if (num == NULL || unit == NULL) {
        return;
    }
    const char *num_text  = lv_label_get_text(num);
    const char *unit_text = lv_label_get_text(unit);

    int nw = text_width(num_text, &ui_font_text);
    int uw = text_width(unit_text, &ui_font_unit);
    int x0 = cell_x + (cell_w - (nw + uw + 1)) / 2;
    if (x0 < cell_x) {
        x0 = cell_x;
    }

    /* 单位底部与数值底部对齐，两者基线视觉一致 */
    int num_bottom  = y + ui_font_text.line_height - ui_font_text.base_line;
    int unit_y      = num_bottom - (ui_font_unit.line_height - ui_font_unit.base_line);

    lv_obj_set_pos(num, x0, y);
    lv_obj_set_width(num, nw + 2);
    lv_obj_set_pos(unit, x0 + nw + 1, unit_y);
    lv_obj_set_width(unit, uw + 2);
}

void UI_MainCreate(void)
{
    memset(s_cache_time, 0, sizeof(s_cache_time));
    memset(s_cache_date, 0, sizeof(s_cache_date));
    memset(s_cache_week, 0, sizeof(s_cache_week));
    memset(s_cache_temp, 0, sizeof(s_cache_temp));
    memset(s_cache_humi, 0, sizeof(s_cache_humi));
    memset(s_cache_row_name, 0, sizeof(s_cache_row_name));
    memset(s_cache_row_code, 0, sizeof(s_cache_row_code));
    memset(s_cache_row_price, 0, sizeof(s_cache_row_price));
    memset(s_cache_row_amt, 0, sizeof(s_cache_row_amt));
    memset(s_cache_row_chg, 0, sizeof(s_cache_row_chg));
    s_stock_count = -1;

    s_scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(s_scr);
    lv_obj_set_style_bg_color(s_scr, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    /* ---------- 状态栏 ---------- */
    for (int i = 0; i < 4; i++) {
        s_wifi_bars[i] = ui_line_create(s_scr, 8 + i * 5, 18 - BAR_H[i], 3, BAR_H[i]);
        wifi_bar_fill(s_wifi_bars[i], false);
    }
    /* 电量：电池外框 + 右侧触点，百分比数字居中显示在框内 */
    lv_obj_t *bat = ui_line_create(s_scr, BAT_X, BAT_Y, BAT_W, BAT_H);
    lv_obj_set_style_bg_opa(bat, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bat, 1, 0);
    lv_obj_set_style_border_color(bat, lv_color_black(), 0);
    lv_obj_set_style_radius(bat, 3, 0);
    lv_obj_t *bat_cap = ui_line_create(s_scr, BAT_X + BAT_W, BAT_Y + (BAT_H - BAT_CAP_H) / 2,
                                       BAT_CAP_W, BAT_CAP_H);
    lv_obj_set_style_radius(bat_cap, 1, 0);
    s_lbl_battery = ui_label_create(s_scr, &ui_font_chg, BAT_X + 1, BAT_Y + 1, BAT_W - 2,
                                    LV_TEXT_ALIGN_CENTER);

    /* ---------- 左侧 1/3：时间 / 日期 / 星期 / 温湿度 ---------- */
    s_lbl_time = ui_label_create(s_scr, &ui_font_time, 0, 30, LEFT_W, LV_TEXT_ALIGN_CENTER);
    s_lbl_date = ui_label_create(s_scr, &ui_font_small, 0, 72, LEFT_W, LV_TEXT_ALIGN_CENTER);
    s_lbl_week = ui_label_create(s_scr, &ui_font_small, 0, 90, LEFT_W, LV_TEXT_ALIGN_CENTER);

    s_lbl_temp  = ui_label_create(s_scr, &ui_font_text, 0, 112, 82, LV_TEXT_ALIGN_LEFT);
    s_unit_temp = ui_label_create(s_scr, &ui_font_unit, 0, 0, 20, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(s_unit_temp, "°C");
    lv_obj_t *cap_temp = ui_label_create(s_scr, &ui_font_small, 0, 133, 82, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(cap_temp, "温度");

    ui_line_create(s_scr, 83, 112, 1, 36);

    s_lbl_humi  = ui_label_create(s_scr, &ui_font_text, 84, 112, 82, LV_TEXT_ALIGN_LEFT);
    s_unit_humi = ui_label_create(s_scr, &ui_font_unit, 84, 0, 20, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(s_unit_humi, "%");
    lv_obj_t *cap_humi = ui_label_create(s_scr, &ui_font_small, 84, 133, 82, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(cap_humi, "湿度");

    /* ---------- 左下角：上证指数 / 深证成指 分时折线 ---------- */
    for (int i = 0; i < IDX_MAX; i++) {
        int y0 = IDX_Y0 + i * IDX_H;

        s_idx[i].name  = ui_label_create(s_scr, &ui_font_small, IDX_NAME_X, y0, IDX_NAME_W,
                                         LV_TEXT_ALIGN_LEFT);
        /* 数字用 14px 大字号，label 下沉 3px 后字底与名称齐平（实测比基线对齐再低 1px 更贴合） */
        s_idx[i].chg   = ui_label_create(s_scr, &ui_font_idx, IDX_CHG_X, y0 + 3, IDX_CHG_W,
                                         LV_TEXT_ALIGN_LEFT);
        s_idx[i].price = ui_label_create(s_scr, &ui_font_idx, IDX_PRICE_X, y0 + 3, IDX_PRICE_W,
                                         LV_TEXT_ALIGN_RIGHT);

        /* 折线外框：上下左右各 1px */
        ui_line_create(s_scr, IDX_FRAME_X, y0 + IDX_FRAME_Y, IDX_FRAME_W, 1);
        ui_line_create(s_scr, IDX_FRAME_X, y0 + IDX_FRAME_Y + IDX_FRAME_H - 1, IDX_FRAME_W, 1);
        ui_line_create(s_scr, IDX_FRAME_X, y0 + IDX_FRAME_Y, 1, IDX_FRAME_H);
        ui_line_create(s_scr, IDX_FRAME_X + IDX_FRAME_W - 1, y0 + IDX_FRAME_Y, 1, IDX_FRAME_H);

        /* 昨收基准线：与折线同区域，虚线画在折线下方 */
        s_idx[i].base = lv_line_create(s_scr);
        lv_obj_set_pos(s_idx[i].base, IDX_FRAME_X + 1, y0 + IDX_FRAME_Y + 1);
        lv_obj_set_size(s_idx[i].base, IDX_CHART_W, IDX_CHART_H);
        lv_obj_set_style_line_width(s_idx[i].base, 1, 0);
        lv_obj_set_style_line_color(s_idx[i].base, lv_color_black(), 0);
        lv_obj_set_style_line_dash_width(s_idx[i].base, 3, 0);
        lv_obj_set_style_line_dash_gap(s_idx[i].base, 3, 0);
        lv_obj_add_flag(s_idx[i].base, LV_OBJ_FLAG_HIDDEN);

        s_idx[i].line = lv_line_create(s_scr);
        lv_obj_set_pos(s_idx[i].line, IDX_FRAME_X + 1, y0 + IDX_FRAME_Y + 1);
        lv_obj_set_size(s_idx[i].line, IDX_CHART_W, IDX_CHART_H);
        lv_obj_set_style_line_width(s_idx[i].line, 1, 0);
        lv_obj_set_style_line_color(s_idx[i].line, lv_color_black(), 0);
        lv_obj_set_style_line_rounded(s_idx[i].line, false, 0);

        s_cache_idx_sum[i] = 0xFFFF;
        s_cache_idx_base[i] = -1;
    }

    /* 左右分隔线：从屏幕最顶部画到底部 */
    ui_line_create(s_scr, LEFT_W, 0, 1, MAIN_H);

    /* ---------- 右侧 2/3：股票表头 ---------- */
    lv_obj_t *h_name = ui_label_create(s_scr, &ui_font_head, STOCK_X, 2, STOCK_NAME_W,
                                       LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(h_name, "名称/代码");
    lv_obj_t *h_chg = ui_label_create(s_scr, &ui_font_head, STOCK_CHG_X + 4, 2, STOCK_CHG_W - 22,
                                      LV_TEXT_ALIGN_RIGHT);
    lv_label_set_text(h_chg, "涨跌幅");
    lv_obj_t *h_amt = ui_label_create(s_scr, &ui_font_head, STOCK_RIGHT_X, 2, STOCK_RIGHT_W,
                                      LV_TEXT_ALIGN_RIGHT);
    lv_label_set_text(h_amt, "涨跌额/最新价");

    ui_line_create(s_scr, STOCK_X, 14, MAIN_W - STOCK_X - 9, 1);

    /* ---------- 股票行 ---------- */
    for (int i = 0; i < STOCK_ROWS; i++) {
        s_rows[i].name  = ui_label_create(s_scr, &ui_font_small, STOCK_X, 0, STOCK_NAME_W,
                                          LV_TEXT_ALIGN_LEFT);
        s_rows[i].code  = ui_label_create(s_scr, &ui_font_tiny, STOCK_X, 0, STOCK_NAME_W,
                                          LV_TEXT_ALIGN_LEFT);
        s_rows[i].chg   = ui_label_create(s_scr, &ui_font_pct, STOCK_CHG_X, 0, STOCK_CHG_W,
                                          LV_TEXT_ALIGN_RIGHT);
        s_rows[i].amt   = ui_label_create(s_scr, &ui_font_chg, STOCK_RIGHT_X, 0, STOCK_RIGHT_W,
                                          LV_TEXT_ALIGN_RIGHT);
        s_rows[i].price = ui_label_create(s_scr, &ui_font_chg, STOCK_RIGHT_X, 0, STOCK_RIGHT_W,
                                          LV_TEXT_ALIGN_RIGHT);
    }

    /* 空状态提示 */
    s_lbl_stock_empty = ui_label_create(s_scr, &ui_font_small, LEFT_W + 1, 140, MAIN_W - LEFT_W - 1,
                                        LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(s_lbl_stock_empty, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(s_lbl_stock_empty, 40);
    lv_label_set_text(s_lbl_stock_empty, "未添加股票\n请在手机端设置");

    UI_MainSetStockCount(0);
    lv_scr_load(s_scr);
}

void UI_MainShow(void)
{
    if (s_scr) {
        lv_scr_load(s_scr);
    }
}

void UI_MainSetTime(bool valid, int hour, int minute)
{
    char buf[12];
    if (valid) {
        snprintf(buf, sizeof(buf), "%02d:%02d", hour, minute);
    } else {
        snprintf(buf, sizeof(buf), "--:--");
    }
    if (strcmp(buf, s_cache_time) == 0) {
        return;
    }
    strncpy(s_cache_time, buf, sizeof(s_cache_time) - 1);
    if (s_lbl_time) {
        lv_label_set_text(s_lbl_time, buf);
    }
}

void UI_MainSetDate(bool valid, int year, int month, int day, int wday)
{
    char buf[20];
    char week[12];
    if (valid) {
        snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
        if (wday < 0 || wday > 6) {
            wday = 0;
        }
        snprintf(week, sizeof(week), "星期%s", WEEK_CN[wday]);
    } else {
        snprintf(buf, sizeof(buf), "---- -- --");
        snprintf(week, sizeof(week), "星期-");
    }

    if (strcmp(buf, s_cache_date) != 0) {
        strncpy(s_cache_date, buf, sizeof(s_cache_date) - 1);
        if (s_lbl_date) {
            lv_label_set_text(s_lbl_date, buf);
        }
    }
    if (strcmp(week, s_cache_week) != 0) {
        strncpy(s_cache_week, week, sizeof(s_cache_week) - 1);
        if (s_lbl_week) {
            lv_label_set_text(s_lbl_week, week);
        }
    }
}

void UI_MainSetTempHumi(bool valid, float temp, float humi)
{
    char tbuf[12];
    char hbuf[12];
    if (valid) {
        snprintf(tbuf, sizeof(tbuf), "%.1f", temp);
        snprintf(hbuf, sizeof(hbuf), "%.0f", humi);
    } else {
        snprintf(tbuf, sizeof(tbuf), "--");
        snprintf(hbuf, sizeof(hbuf), "--");
    }

    if (strcmp(tbuf, s_cache_temp) != 0) {
        strncpy(s_cache_temp, tbuf, sizeof(s_cache_temp) - 1);
        if (s_lbl_temp) {
            lv_label_set_text(s_lbl_temp, tbuf);
            place_value(s_lbl_temp, s_unit_temp, 0, 82, 112);
        }
    }
    if (strcmp(hbuf, s_cache_humi) != 0) {
        strncpy(s_cache_humi, hbuf, sizeof(s_cache_humi) - 1);
        if (s_lbl_humi) {
            lv_label_set_text(s_lbl_humi, hbuf);
            place_value(s_lbl_humi, s_unit_humi, 84, 82, 112);
        }
    }
}

/// <summary>刷新左上角 WiFi 信号格：已连接按 bars 填充，未连接全部空心</summary>
void UI_MainSetWifi(bool connected, int bars)
{
    if (bars < 0) {
        bars = 0;
    }
    if (bars > 4) {
        bars = 4;
    }
    for (int i = 0; i < 4; i++) {
        wifi_bar_fill(s_wifi_bars[i], connected && i < bars);
    }
}

/// <summary>更新电量显示（电池框内的百分比数字）</summary>
void UI_MainSetBattery(uint8_t percent)
{
    static char s_cache_pct[8] = {0};
    char        buf[8];

    if (percent > 100) {
        percent = 100;
    }
    snprintf(buf, sizeof(buf), "%u", (unsigned)percent);
    if (strcmp(buf, s_cache_pct) != 0) {
        strncpy(s_cache_pct, buf, sizeof(s_cache_pct) - 1);
        if (s_lbl_battery) {
            lv_label_set_text(s_lbl_battery, buf);
        }
    }
}

/// <summary>按行数重新排布股票行</summary>
static void stock_layout(int count)
{
    int area  = MAIN_H - STOCK_TOP - 2;
    int row_h = 36;
    if (count > 0) {
        row_h = area / count;
        if (row_h > 56) {
            row_h = 56;
        }
        if (row_h < 30) {
            row_h = 30;
        }
    }

    for (int i = 0; i < STOCK_ROWS; i++) {
        bool shown = (i < count);
        set_shown(s_rows[i].name, shown);
        set_shown(s_rows[i].code, shown);
        set_shown(s_rows[i].chg, shown);
        set_shown(s_rows[i].amt, shown);
        set_shown(s_rows[i].price, shown);
        if (!shown) {
            continue;
        }

        int y0 = STOCK_TOP + i * row_h;
        int ny = y0 + (row_h - 26) / 2;  /* 名称 + 代码 两行整体垂直居中 */
        int cy = y0 + (row_h - 27) / 2;  /* 涨跌额 + 最新价 两行整体垂直居中 */

        lv_obj_set_pos(s_rows[i].name, STOCK_X, ny);
        lv_obj_set_pos(s_rows[i].code, STOCK_X, ny + 16);
        lv_obj_set_pos(s_rows[i].chg, STOCK_CHG_X, y0 + (row_h - 18) / 2);
        lv_obj_set_pos(s_rows[i].amt, STOCK_RIGHT_X, cy);
        lv_obj_set_pos(s_rows[i].price, STOCK_RIGHT_X, cy + 13);
    }
}

void UI_MainSetStockCount(int count)
{
    if (count < 0) {
        count = 0;
    }
    if (count > STOCK_ROWS) {
        count = STOCK_ROWS;
    }
    if (count == s_stock_count) {
        return;
    }
    s_stock_count = count;
    stock_layout(count);

    set_shown(s_lbl_stock_empty, count == 0);
}

void UI_MainSetStockRow(int index, const char *name, const char *code, const char *price,
                        const char *amt, const char *chg, bool up)
{
    if (index < 0 || index >= STOCK_ROWS) {
        return;
    }
    stock_row_ui_t *row = &s_rows[index];

    const char *n = name ? name : "";
    const char *c = code ? code : "";
    const char *p = price ? price : "--";
    const char *a = amt ? amt : "--";
    const char *g = chg ? chg : "--";

    /* 上涨在涨跌幅前加向上箭头，下跌只显示负号 */
    char chg_text[24];
    if (up) {
        snprintf(chg_text, sizeof(chg_text), "▲%s", g);
    } else {
        snprintf(chg_text, sizeof(chg_text), "%s", g);
    }

    if (row->name && strcmp(n, s_cache_row_name[index]) != 0) {
        strncpy(s_cache_row_name[index], n, sizeof(s_cache_row_name[index]) - 1);
        lv_label_set_text(row->name, n);
    }
    if (row->code && strcmp(c, s_cache_row_code[index]) != 0) {
        strncpy(s_cache_row_code[index], c, sizeof(s_cache_row_code[index]) - 1);
        lv_label_set_text(row->code, c);
    }
    if (row->price && strcmp(p, s_cache_row_price[index]) != 0) {
        strncpy(s_cache_row_price[index], p, sizeof(s_cache_row_price[index]) - 1);
        lv_label_set_text(row->price, p);
    }
    if (row->amt && strcmp(a, s_cache_row_amt[index]) != 0) {
        strncpy(s_cache_row_amt[index], a, sizeof(s_cache_row_amt[index]) - 1);
        lv_label_set_text(row->amt, a);
    }
    if (row->chg && strcmp(chg_text, s_cache_row_chg[index]) != 0) {
        strncpy(s_cache_row_chg[index], chg_text, sizeof(s_cache_row_chg[index]) - 1);
        lv_label_set_text(row->chg, chg_text);
    }
}

/// <summary>折线点校验和，用于判断是否需要重绘</summary>
static uint16_t series_sum(const uint8_t *ys, int count)
{
    uint16_t sum = (uint16_t)count;
    for (int i = 0; i < count; i++) {
        sum = (uint16_t)(sum * 131u + ys[i]);
    }
    return sum;
}

/// <summary>指数名称取简写：上证指数→上证，深证成指→深证</summary>
static void format_index_name(const char *name, char *out, size_t out_size)
{
    if (name == NULL) {
        out[0] = '\0';
        return;
    }
    if (strncmp(name, "上证指数", 12) == 0) {
        snprintf(out, out_size, "上证");
    } else if (strncmp(name, "深证成指", 12) == 0) {
        snprintf(out, out_size, "深证");
    } else {
        snprintf(out, out_size, "%s", name);
    }
}

void UI_MainSetIndex(int index, const char *name, const char *price, const char *chg,
                     const uint8_t *ys, int count, bool base_valid, uint8_t base_y)
{
    if (index < 0 || index >= IDX_MAX) {
        return;
    }
    index_ui_t *ui = &s_idx[index];

    const char *g = chg ? chg : "--";
    const char *p = (price && price[0]) ? price : "--";

    char short_name[16];
    format_index_name(name, short_name, sizeof(short_name));

    if (ui->name && strcmp(short_name, s_cache_idx_name[index]) != 0) {
        strncpy(s_cache_idx_name[index], short_name, sizeof(s_cache_idx_name[index]) - 1);
        lv_label_set_text(ui->name, short_name);
    }
    if (ui->chg && strcmp(g, s_cache_idx_chg[index]) != 0) {
        strncpy(s_cache_idx_chg[index], g, sizeof(s_cache_idx_chg[index]) - 1);
        lv_label_set_text(ui->chg, g);
    }
    if (ui->price && strcmp(p, s_cache_idx_price[index]) != 0) {
        strncpy(s_cache_idx_price[index], p, sizeof(s_cache_idx_price[index]) - 1);
        lv_label_set_text(ui->price, p);
    }

    /* 昨收基准线：位置变化时才重设点，避免每次刷新都重绘 */
    int base_px    = (base_y * (IDX_CHART_H - 1)) / 255;
    int base_state = (base_valid && ui->base) ? (base_px + 1) : 0;
    if (base_state != s_cache_idx_base[index]) {
        s_cache_idx_base[index] = base_state;
        if (base_state != 0) {
            s_idx_base_pts[index][0].x = 0;
            s_idx_base_pts[index][0].y = (lv_coord_t)base_px;
            s_idx_base_pts[index][1].x = IDX_CHART_W - 1;
            s_idx_base_pts[index][1].y = (lv_coord_t)base_px;
            lv_line_set_points(ui->base, s_idx_base_pts[index], 2);
            lv_obj_clear_flag(ui->base, LV_OBJ_FLAG_HIDDEN);
        } else if (ui->base) {
            lv_line_set_points(ui->base, NULL, 0);
            lv_obj_add_flag(ui->base, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* 折线：点数变化或数据变化时才重设，避免整屏反复重绘 */
    if (count > IDX_PTS) {
        count = IDX_PTS;
    }
    uint16_t sum = (count >= 2) ? series_sum(ys, count) : 0;
    if (sum == s_cache_idx_sum[index]) {
        return;
    }
    s_cache_idx_sum[index] = sum;

    if (ui->line == NULL || count < 2) {
        if (ui->line) {
            lv_line_set_points(ui->line, NULL, 0);
        }
        return;
    }

    int step_x = (IDX_CHART_W - 1);
    for (int i = 0; i < count; i++) {
        /* 横坐标按交易日时间轴定位：i 是当天第几分钟，画满全天宽度 */
        s_idx_pts[index][i].x = (lv_coord_t)((i * step_x) / IDX_TOTAL_MIN);
        s_idx_pts[index][i].y = (lv_coord_t)((ys[i] * (IDX_CHART_H - 1)) / 255);
    }
    lv_line_set_points(ui->line, s_idx_pts[index], (uint16_t)count);
}
