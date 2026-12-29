#pragma once

#include "esp_err.h"
#include "lvgl.h"

/* Initialize mmap assets, the LVGL flash filesystem, image decoder, and MiSans FreeType fonts. */
esp_err_t app_assets_init(void);

const lv_font_t *app_assets_font_14(void);
const lv_font_t *app_assets_font_20(void);
const lv_font_t *app_assets_font_24(void);
const lv_font_t *app_assets_font_26(void);

#define APP_COUNTDOWN_FONT_SIZE 128
#define APP_SCORE_FONT_SIZE     48
#define APP_ASSET_REVEAL_HEAD    "A:reveal_head_placeholder.png"
#define APP_ASSET_REVEAL_CHEST   "A:chest_target.png"
#define APP_ASSET_REVEAL_HALF    "A:reveal_half_placeholder.png"
#define APP_ASSET_MOTION_RUNNER  "A:motion_runner_placeholder.png"
#define APP_ASSET_REVEAL_PORTRAIT "A:reveal_portrait_placeholder.png"

/* Creates the shared large font on first use. Returns NULL on failure. */
const lv_font_t *app_assets_countdown_font(void);

/* Creates the shared calibration-result font on first use. Returns NULL on failure. */
const lv_font_t *app_assets_score_font(void);
