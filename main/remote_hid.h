#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "app_features.h"
#include "lvgl.h"

typedef enum {
    REMOTE_KEY_LOOKBON_JOY_UP = 0x1001,
    REMOTE_KEY_LOOKBON_JOY_DOWN,
    REMOTE_KEY_LOOKBON_JOY_LEFT,
    REMOTE_KEY_LOOKBON_JOY_RIGHT,
    REMOTE_KEY_LOOKBON_BTN_O,
    REMOTE_KEY_LOOKBON_BTN_A,
    REMOTE_KEY_LOOKBON_BTN_B,
    REMOTE_KEY_LOOKBON_BTN_C,
    REMOTE_KEY_LOOKBON_BTN_D,
    REMOTE_KEY_LOOKBON_BTN_BACK,
} remote_key_t;

esp_err_t remote_hid_start(lv_display_t *disp);

/* Optional motion-page confirmation handler. Runs only in the LVGL context. */
void remote_hid_set_motion_confirm_handler(void (*handler)(uint64_t pressed_ms));

#if APP_ENABLE_DEVICE_VERIFY
/* Test firmware only: reuse the production key queue without touching BLE state. */
esp_err_t remote_hid_test_inject_key(uint32_t key, bool confirm_edge);
void remote_hid_test_set_joystick(uint32_t key);
#endif

