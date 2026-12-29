#pragma once
#include "lvgl.h"
#include "remote_hid.h"
#include <stdbool.h>
#include <stdint.h>

#define PC_W 800
#define PC_H 480

uint64_t pc_now(void);
void pc_advance(uint64_t ms);
void pc_advance_polled(uint64_t ms);
void pc_key_down(uint32_t key);
void pc_key_up(void);
void pc_key(uint32_t key);
void pc_pointer(int x, int y, bool down);
void pc_click(int x, int y);
void pc_click_logical(int x, int y);
void pc_set_display_rotation(int rotation);
int pc_display_rotation(void);
int pc_logical_width(void);
int pc_logical_height(void);
void pc_refresh(void);
bool pc_screenshot(const char *name);
uint32_t pc_pixel(int x, int y);
uint64_t pc_frame_hash(void);
uint64_t pc_flush_count(void);
bool pc_window_visible(void);
bool pc_window_key(int vk);
bool pc_window_resize(int width, int height);
bool pc_window_click(int x, int y);
void pc_seed(uint32_t seed);
unsigned pc_object_count(void);
unsigned pc_timer_count(void);
int pc_run_test(const char *id);
