#include "assets_init.h"
#include <stdio.h>
#include "src/libs/freetype/lv_freetype_private.h"

static lv_font_t *font14, *font20, *font24, *font26, *font48, *font128;
static lv_font_t *font_create(unsigned size)
{
    return lv_freetype_font_create("MiSans/ttf/MiSans-Regular.ttf",
           LV_FREETYPE_FONT_RENDER_MODE_BITMAP, size, LV_FREETYPE_FONT_STYLE_NORMAL);
}

esp_err_t app_assets_init(void)
{
    /* LVGL stdio drive A: maps to the selected asset-root working directory. */
    if (!lv_freetype_get_context() && lv_freetype_init(96) != LV_RESULT_OK) return ESP_FAIL;
    font14 = font_create(14); font20 = font_create(20);
    font24 = font_create(24); font26 = font_create(26);
    return font14 && font20 && font24 && font26 ? ESP_OK : ESP_FAIL;
}
const lv_font_t *app_assets_font_14(void) { return font14; }
const lv_font_t *app_assets_font_20(void) { return font20; }
const lv_font_t *app_assets_font_24(void) { return font24; }
const lv_font_t *app_assets_font_26(void) { return font26; }
const lv_font_t *app_assets_countdown_font(void)
{
    if (!font128) font128 = font_create(APP_COUNTDOWN_FONT_SIZE);
    return font128;
}
const lv_font_t *app_assets_score_font(void)
{
    if (!font48) font48 = font_create(APP_SCORE_FONT_SIZE);
    return font48;
}
