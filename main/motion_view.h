#pragma once

#include "lvgl.h"
#include "motion_flow.h"

/* All calls run in the LVGL context. */
void motion_view_open(lv_obj_t *parent, motion_mode_t mode, void (*return_cb)(void));
void motion_view_confirm(void);
void motion_view_close(void);
