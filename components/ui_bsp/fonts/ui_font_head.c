/*******************************************************************************
 * Size: 10 px
 * Bpp: 1
 * Opts: --font C:\Windows\Fonts\simhei.ttf --size 10 --bpp 1 --format lvgl --lv-include lvgl.h -r 0x2F -r 0x4EE3 -r 0x4EF7 -r 0x540D -r 0x5E45 -r 0x65B0 -r 0x6700 -r 0x6DA8 -r 0x7801 -r 0x79F0 -r 0x8DCC -r 0x989D --no-compress -o E:\JeffWork\RLCD_ESP32_S3\mywork\components\ui_bsp\fonts\ui_font_head.c
 ******************************************************************************/

#ifdef LV_LVGL_H_INCLUDE_SIMPLE
#include "lvgl.h"
#else
#include "lvgl.h"
#endif

#ifndef UI_FONT_HEAD
#define UI_FONT_HEAD 1
#endif

#if UI_FONT_HEAD

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+002F "/" */
    0x8, 0x84, 0x42, 0x22, 0x10,

    /* U+4EE3 "代" */
    0x14, 0x9, 0x62, 0x41, 0x9e, 0x6c, 0x8, 0x82,
    0x20, 0x85, 0x20, 0x80,

    /* U+4EF7 "价" */
    0x24, 0x26, 0x14, 0x9a, 0x35, 0x22, 0x91, 0x48,
    0xa4, 0x62, 0x0,

    /* U+540D "名" */
    0x10, 0x3e, 0x42, 0x94, 0x8, 0x3f, 0xe1, 0x3f,
    0x21,

    /* U+5E45 "幅" */
    0x4f, 0xa0, 0x3f, 0xdb, 0xed, 0xfe, 0x96, 0xfe,
    0x9f, 0x40, 0x80,

    /* U+65B0 "新" */
    0x20, 0x11, 0xff, 0xa, 0x87, 0xb9, 0x2b, 0xf4,
    0xca, 0x2d, 0x32, 0x80,

    /* U+6700 "最" */
    0x7f, 0x3f, 0x9f, 0xdf, 0xe5, 0x3, 0xb9, 0xd4,
    0xb4, 0x35, 0x0,

    /* U+6DA8 "涨" */
    0x5a, 0x82, 0xa9, 0xb1, 0x48, 0x17, 0xc6, 0xc4,
    0xa9, 0x2a, 0x4b, 0x40, 0x0,

    /* U+7801 "码" */
    0xff, 0x22, 0x91, 0x4f, 0x2d, 0x7e, 0x85, 0xda,
    0xa1, 0x1, 0x0,

    /* U+79F0 "称" */
    0x14, 0x19, 0x2, 0xbb, 0xea, 0x62, 0x1e, 0x8a,
    0xa8, 0xa8, 0x26, 0x0,

    /* U+8DCC "跌" */
    0x0, 0x1f, 0x44, 0xd1, 0x3f, 0x35, 0x17, 0xf5,
    0x11, 0x6a, 0x62, 0x41, 0x0,

    /* U+989D "额" */
    0x27, 0xfd, 0x22, 0x8f, 0xee, 0xb2, 0xdb, 0xc8,
    0xea, 0x5c, 0x80
};


/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 80, .box_w = 5, .box_h = 8, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 5, .adv_w = 160, .box_w = 10, .box_h = 9, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 17, .adv_w = 160, .box_w = 9, .box_h = 9, .ofs_x = 1, .ofs_y = -1},
    {.bitmap_index = 28, .adv_w = 160, .box_w = 8, .box_h = 9, .ofs_x = 1, .ofs_y = -1},
    {.bitmap_index = 37, .adv_w = 160, .box_w = 9, .box_h = 9, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 48, .adv_w = 160, .box_w = 9, .box_h = 10, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 60, .adv_w = 160, .box_w = 9, .box_h = 9, .ofs_x = 1, .ofs_y = -1},
    {.bitmap_index = 71, .adv_w = 160, .box_w = 10, .box_h = 10, .ofs_x = 0, .ofs_y = -2},
    {.bitmap_index = 84, .adv_w = 160, .box_w = 9, .box_h = 9, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 95, .adv_w = 160, .box_w = 10, .box_h = 9, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 107, .adv_w = 160, .box_w = 10, .box_h = 10, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 120, .adv_w = 160, .box_w = 9, .box_h = 9, .ofs_x = 1, .ofs_y = -1}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/

static const uint16_t unicode_list_0[] = {
    0x0, 0x4eb4, 0x4ec8, 0x53de, 0x5e16, 0x6581, 0x66d1, 0x6d79,
    0x77d2, 0x79c1, 0x8d9d, 0x986e
};

/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 47, .range_length = 39023, .glyph_id_start = 1,
        .unicode_list = unicode_list_0, .glyph_id_ofs_list = NULL, .list_length = 12, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
    }
};



/*--------------------
 *  ALL CUSTOM DATA
 *--------------------*/

#if LV_VERSION_CHECK(8, 0, 0)
/*Store all the custom data of the font*/
static  lv_font_fmt_txt_glyph_cache_t cache;
static const lv_font_fmt_txt_dsc_t font_dsc = {
#else
static lv_font_fmt_txt_dsc_t font_dsc = {
#endif
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = NULL,
    .kern_scale = 0,
    .cmap_num = 1,
    .bpp = 1,
    .kern_classes = 0,
    .bitmap_format = 0,
#if LV_VERSION_CHECK(8, 0, 0)
    .cache = &cache
#endif
};


/*-----------------
 *  PUBLIC FONT
 *----------------*/

/*Initialize a public general font descriptor*/
#if LV_VERSION_CHECK(8, 0, 0)
const lv_font_t ui_font_head = {
#else
lv_font_t ui_font_head = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 11,          /*The maximum line height required by the font*/
    .base_line = 2,             /*Baseline measured from the bottom of the line*/
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = -1,
    .underline_thickness = 0,
#endif
    .dsc = &font_dsc           /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
};



#endif /*#if UI_FONT_HEAD*/

