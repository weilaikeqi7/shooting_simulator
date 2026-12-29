#pragma once

#include "lvgl.h"
#include "reveal_flow.h"

#define REVEAL_VIEW_WIDTH  480
#define REVEAL_VIEW_HEIGHT 800

/* All calls and the timer callback run in the LVGL context. */
void reveal_view_open(lv_obj_t *parent, reveal_mode_t mode, void (*return_cb)(void));
void reveal_view_confirm(void);
void reveal_view_close(void);
const void *reveal_view_asset_src(reveal_asset_t asset);
