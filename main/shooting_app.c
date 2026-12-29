#include "shooting_app.h"

#include "assets_init.h"
#include "calibration_score.h"
#include "chest_target_image.h"
#include "front_sight_image.h"
#include "motion_view.h"
#include "remote_hid.h"
#include "reveal_view.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "src/draw/lv_image_decoder_private.h"

#include "esp_log.h"
#if defined(ESP_PLATFORM)
#include "esp_lv_adapter.h"
#else
#include "pc_sim.h"
#endif

#define DISP_W                 800
#define DISP_H                 480
#define PX_PER_CM              52
#define AIM_MOVE_STEP_PX       4
#define CAL_MOVE_STEP_PX       6
#define FAST_MOVE_STEP_PX      24
#define ROUND_TARGET_DIAM_PX   ((3 * PX_PER_CM) / 2)
#define CHEST_TARGET_SIZE_PX   300
#define CHEST_STATUS_UPDATE_MS 120
#define AIM_FIXED_TARGET_CX    250
#define AIM_FIXED_TARGET_CY    225
#define AIM_TARGET_SIZE_PX     450
#define AIM_TARGET_SCALE       ((AIM_TARGET_SIZE_PX * LV_SCALE_NONE) / CHEST_TARGET_SIZE_PX)
#define AIM_FRONT_W            FRONT_SIGHT_IMG_W
#define AIM_FRONT_H            FRONT_SIGHT_IMG_H
#define AIM_FRONT_RING_PAD     3
#define AIM_FRONT_WRAP_W       (AIM_FRONT_W + AIM_FRONT_RING_PAD * 2)
#define AIM_FRONT_WRAP_H       (AIM_FRONT_H + AIM_FRONT_RING_PAD * 2)
#define AIM_FRONT_RING_WIDTH   12
#define AIM_PEEP_RING_WIDTH    14
#define AIM_PEEP_MIN_DIAM      90
#define AIM_PEEP_MAX_DIAM      280
#define AIM_PEEP_STEP          12
#define AIM_COLOR_TEXT         0x17202A
#define AIM_COLOR_GUIDE        0x34414D
#define AIM_COLOR_ALIGNED      0x087A3E
#define FONT_14                app_assets_font_14()
#define FONT_20                app_assets_font_20()
#define FONT_24                app_assets_font_24()
#define FONT_26                app_assets_font_26()

typedef enum {
    APP_SCENE_MENU,
    APP_SCENE_AIM,
    APP_SCENE_CAL_CIRCLE,
    APP_SCENE_CAL_CHEST,
    APP_SCENE_MOTION_MENU,
    APP_SCENE_REVEAL_MENU,
    APP_SCENE_MOTION_MODE,
    APP_SCENE_REVEAL_MODE,
} app_scene_t;

typedef enum {
    CAL_PHASE_COLLECT,
    CAL_PHASE_SHOW_POINTS,
    CAL_PHASE_SHOW_RESULT,
} cal_phase_t;

typedef calibration_point_t point_i_t;

typedef struct {
    const char *title;
    app_scene_t scene;
} menu_item_t;

static const char *TAG = "shooting_app";

static lv_obj_t *s_screen;
static lv_obj_t *s_title;
static lv_obj_t *s_status;
static lv_obj_t *s_target;
static lv_display_t *s_disp;
static app_scene_t s_scene = APP_SCENE_MENU;
static uint8_t s_menu_index;
static uint8_t s_motion_index;
static uint8_t s_reveal_index;
static bool s_portrait_mode;

static point_i_t s_target_pos;
static point_i_t s_saved_points[4];
static uint8_t s_point_index;
static cal_phase_t s_cal_phase;
static bool s_cal_is_chest;
static uint32_t s_last_status_tick;

static lv_obj_t *s_front_sight;
static lv_obj_t *s_peep;
static lv_obj_t *s_aim_target;
static point_i_t s_front_pos;
static point_i_t s_peep_pos;
static int32_t s_peep_diam;
static bool s_aim_linked;

static const point_i_t s_four_point_defaults[4] = {
    { DISP_W / 2, DISP_H / 2 },
    { DISP_W / 4, DISP_H / 4 },
    { (DISP_W * 3) / 4, DISP_H / 4 },
    { DISP_W / 4, (DISP_H * 3) / 4 },
};

static lv_image_dsc_t s_chest_cal_dsc;
static uint8_t *s_chest_cal_pixels;
static bool s_chest_cal_image_ready;
static bool s_chest_cal_image_tried;

static const menu_item_t s_menu_items[] = {
    { "1  联动瞄准模拟", APP_SCENE_AIM },
    { "2  圆靶四点校准", APP_SCENE_CAL_CIRCLE },
    { "3  胸环靶四点校准", APP_SCENE_CAL_CHEST },
    { "4  运动目标", APP_SCENE_MOTION_MENU },
    { "5  隐显目标", APP_SCENE_REVEAL_MENU },
};

static const char *const s_motion_modes[] = { "训练模式", "考试模式" };
static const char *const s_reveal_modes[] = { "步", "轻", "狙" };

static const lv_point_precise_t s_front_ring_points[] = {
    { 108.500f, 78.000f }, { 108.254f, 84.959f }, { 107.520f, 91.851f }, { 106.304f, 98.610f },
    { 104.618f, 105.171f }, { 102.478f, 111.469f }, { 99.905f, 117.445f }, { 96.924f, 123.042f },
    { 93.562f, 128.205f }, { 89.854f, 132.884f }, { 85.834f, 137.034f }, { 81.541f, 140.616f },
    { 77.017f, 143.595f }, { 72.305f, 145.943f }, { 67.450f, 147.636f }, { 62.499f, 148.658f },
    { 57.500f, 149.000f }, { 52.501f, 148.658f }, { 47.550f, 147.636f }, { 42.695f, 145.943f },
    { 37.983f, 143.595f }, { 33.459f, 140.616f }, { 29.166f, 137.034f }, { 25.146f, 132.884f },
    { 21.438f, 128.205f }, { 18.076f, 123.042f }, { 15.095f, 117.445f }, { 12.522f, 111.469f },
    { 10.382f, 105.171f }, { 8.696f, 98.610f }, { 7.480f, 91.851f }, { 6.746f, 84.959f },
    { 6.500f, 78.000f }, { 6.746f, 71.041f }, { 7.480f, 64.149f }, { 8.696f, 57.390f },
    { 10.382f, 50.829f }, { 12.522f, 44.531f }, { 15.095f, 38.555f }, { 18.076f, 32.958f },
    { 21.438f, 27.795f }, { 25.146f, 23.116f }, { 29.166f, 18.966f }, { 33.459f, 15.384f },
    { 37.983f, 12.405f }, { 42.695f, 10.057f }, { 47.550f, 8.364f }, { 52.501f, 7.342f },
    { 57.500f, 7.000f }, { 62.499f, 7.342f }, { 67.450f, 8.364f }, { 72.305f, 10.057f },
    { 77.017f, 12.405f }, { 81.541f, 15.384f }, { 85.834f, 18.966f }, { 89.854f, 23.116f },
    { 93.562f, 27.795f }, { 96.924f, 32.958f }, { 99.905f, 38.555f }, { 102.478f, 44.531f },
    { 104.618f, 50.829f }, { 106.304f, 57.390f }, { 107.520f, 64.149f }, { 108.254f, 71.041f },
    { 108.500f, 78.000f },
};

static int32_t clamp_i32(int32_t v, int32_t min_v, int32_t max_v)
{
    if (v < min_v) {
        return min_v;
    }
    if (v > max_v) {
        return max_v;
    }
    return v;
}

static void style_plain(lv_obj_t *obj)
{
    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, int32_t x, int32_t y,
                            const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_clear_flag(label, LV_OBJ_FLAG_SCROLLABLE);
    return label;
}

static lv_obj_t *make_rect(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                           uint32_t fill, lv_opa_t fill_opa, uint32_t border,
                           int32_t border_w, int32_t radius)
{
    lv_obj_t *obj = lv_obj_create(parent);
    style_plain(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(fill), 0);
    lv_obj_set_style_bg_opa(obj, fill_opa, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(obj, border_w, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    return obj;
}

static lv_obj_t *make_circle(lv_obj_t *parent, int32_t cx, int32_t cy, int32_t diam,
                             uint32_t fill, lv_opa_t fill_opa, uint32_t border, int32_t border_w)
{
    return make_rect(parent, cx - diam / 2, cy - diam / 2, diam, diam,
                     fill, fill_opa, border, border_w, LV_RADIUS_CIRCLE);
}

static void set_obj_center(lv_obj_t *obj, int32_t cx, int32_t cy, int32_t w, int32_t h)
{
    lv_obj_set_size(obj, w, h);
    lv_obj_set_pos(obj, cx - w / 2, cy - h / 2);
}

static void set_screen_bg(uint32_t color)
{
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
}

static void focus_main_screen(void)
{
    lv_group_t *group = lv_group_get_default();
    if (group) {
        if (lv_obj_get_group(s_screen) != group) {
            lv_group_add_obj(group, s_screen);
        }
        lv_group_focus_obj(s_screen);
        lv_group_set_editing(group, true);
    }
}

static void clear_scene(void)
{
    motion_view_close();
    reveal_view_close();
    if (s_target) {
        lv_anim_del(s_target, NULL);
    }
    lv_obj_clean(s_screen);
    s_title = NULL;
    s_status = NULL;
    s_target = NULL;
    s_front_sight = NULL;
    s_peep = NULL;
    s_aim_target = NULL;
}

static void set_portrait_mode(bool portrait)
{
    if (s_portrait_mode == portrait && s_screen &&
        lv_obj_get_width(s_screen) == (portrait ? REVEAL_VIEW_WIDTH : DISP_W) &&
        lv_obj_get_height(s_screen) == (portrait ? REVEAL_VIEW_HEIGHT : DISP_H)) {
        return;
    }
#if defined(ESP_PLATFORM)
    if (s_disp) {
        esp_err_t err = esp_lv_adapter_set_rotation(
            s_disp, portrait ? ESP_LV_ADAPTER_ROTATE_90 : ESP_LV_ADAPTER_ROTATE_0);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Display rotation failed: %s", esp_err_to_name(err));
        }
    }
#else
    if (s_disp) {
        pc_set_display_rotation(portrait ? 90 : 0);
    }
#endif
    s_portrait_mode = portrait;
    if (s_screen) {
        lv_obj_set_size(s_screen,
                        portrait ? REVEAL_VIEW_WIDTH : DISP_W,
                        portrait ? REVEAL_VIEW_HEIGHT : DISP_H);
        lv_obj_set_pos(s_screen, 0, 0);
    }
}

static void update_status(const char *text)
{
    if (s_status) {
        lv_label_set_text(s_status, text);
    }
}

static uint8_t blend_channel(uint8_t fg, uint8_t bg, uint8_t alpha)
{
    return (uint8_t)((fg * alpha + bg * (255U - alpha) + 127U) / 255U);
}

static const void *chest_calibration_image_src(void)
{
    if (s_chest_cal_image_tried) {
        return s_chest_cal_image_ready ? (const void *)&s_chest_cal_dsc : CHEST_TARGET_IMAGE_SRC;
    }
    s_chest_cal_image_tried = true;

    lv_image_decoder_dsc_t decoded = { 0 };
    if (lv_image_decoder_open(&decoded, CHEST_TARGET_IMAGE_SRC, NULL) != LV_RESULT_OK ||
        decoded.decoded == NULL || decoded.decoded->header.w != CHEST_TARGET_IMG_W ||
        decoded.decoded->header.h != CHEST_TARGET_IMG_H ||
        decoded.decoded->header.cf != LV_COLOR_FORMAT_ARGB8888) {
        if (decoded.decoder != NULL) {
            lv_image_decoder_close(&decoded);
        }
        return CHEST_TARGET_IMAGE_SRC;
    }

#if LV_COLOR_DEPTH == 16
    const uint32_t bytes_per_pixel = 2;
#else
    const uint32_t bytes_per_pixel = 4;
#endif
    const uint32_t stride = CHEST_TARGET_IMG_W * bytes_per_pixel;
    s_chest_cal_pixels = lv_malloc((size_t)stride * CHEST_TARGET_IMG_H);
    if (s_chest_cal_pixels == NULL) {
        lv_image_decoder_close(&decoded);
        return CHEST_TARGET_IMAGE_SRC;
    }

    const lv_draw_buf_t *source = decoded.decoded;
    for (uint32_t y = 0; y < CHEST_TARGET_IMG_H; y++) {
        const lv_color32_t *src = (const lv_color32_t *)(source->data + y * source->header.stride);
        uint8_t *dst = s_chest_cal_pixels + y * stride;
        for (uint32_t x = 0; x < CHEST_TARGET_IMG_W; x++) {
            const uint8_t alpha = src[x].alpha;
            const uint8_t red = blend_channel(src[x].red, 0x16, alpha);
            const uint8_t green = blend_channel(src[x].green, 0x1c, alpha);
            const uint8_t blue = blend_channel(src[x].blue, 0x26, alpha);
#if LV_COLOR_DEPTH == 16
            ((uint16_t *)dst)[x] = (uint16_t)(((uint16_t)(red >> 3) << 11) |
                                               ((uint16_t)(green >> 2) << 5) |
                                               (uint16_t)(blue >> 3));
#else
            dst[x * bytes_per_pixel] = blue;
            dst[x * bytes_per_pixel + 1] = green;
            dst[x * bytes_per_pixel + 2] = red;
            dst[x * bytes_per_pixel + 3] = 0xff;
#endif
        }
    }
    lv_image_decoder_close(&decoded);

    s_chest_cal_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
#if LV_COLOR_DEPTH == 16
    s_chest_cal_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
#else
    s_chest_cal_dsc.header.cf = LV_COLOR_FORMAT_XRGB8888;
#endif
    s_chest_cal_dsc.header.flags = 0;
    s_chest_cal_dsc.header.w = CHEST_TARGET_IMG_W;
    s_chest_cal_dsc.header.h = CHEST_TARGET_IMG_H;
    s_chest_cal_dsc.header.stride = stride;
    s_chest_cal_dsc.data_size = stride * CHEST_TARGET_IMG_H;
    s_chest_cal_dsc.data = s_chest_cal_pixels;
    s_chest_cal_image_ready = true;
    return &s_chest_cal_dsc;
}

static void load_menu(void);
static void load_aim_scene(void);
static void load_cal_scene(bool chest);
static lv_obj_t *create_chest_target_obj(lv_obj_t *parent);

static void menu_item_event_cb(lv_event_t *e);
static void handle_navigation_key(uint32_t key);

static bool is_navigation_scene(void)
{
    return s_scene == APP_SCENE_MENU ||
           s_scene == APP_SCENE_MOTION_MENU ||
           s_scene == APP_SCENE_REVEAL_MENU ||
           s_scene == APP_SCENE_MOTION_MODE ||
           s_scene == APP_SCENE_REVEAL_MODE;
}

static uint8_t *selected_index(void)
{
    if (s_scene == APP_SCENE_MOTION_MENU || s_scene == APP_SCENE_MOTION_MODE) {
        return &s_motion_index;
    }
    if (s_scene == APP_SCENE_REVEAL_MENU || s_scene == APP_SCENE_REVEAL_MODE) {
        return &s_reveal_index;
    }
    return &s_menu_index;
}

static void navigation_back_event_cb(lv_event_t *e)
{
    (void)e;
    handle_navigation_key(LV_KEY_ESC);
}

static void make_navigation_back(void)
{
    lv_obj_t *button = make_rect(s_screen, 570, 20, 160, 48,
                                0x232a31, LV_OPA_COVER, 0x404953, 2, 6);
    make_label(button, "返回", 58, 12, FONT_20, 0xffffff);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(button, navigation_back_event_cb, LV_EVENT_SHORT_CLICKED, NULL);
}

static void menu_refresh(void)
{
    clear_scene();
    set_screen_bg(0x151a1f);
    s_scene = APP_SCENE_MENU;

    make_label(s_screen, "射击训练", 30, 24, FONT_26, 0xffffff);
    make_label(s_screen, "摇杆或C/D选择   O确认", 34, 62, FONT_20, 0x9fb1c1);

    for (uint8_t i = 0; i < (uint8_t)(sizeof(s_menu_items) / sizeof(s_menu_items[0])); i++) {
        int32_t y = 100 + i * 70;
        uint32_t fill = (i == s_menu_index) ? 0x2d5f83 : 0x232a31;
        uint32_t border = (i == s_menu_index) ? 0x9ad7ff : 0x404953;
        lv_obj_t *row = make_rect(s_screen, 70, y, 660, 54, fill, LV_OPA_COVER, border, 2, 6);
        lv_obj_t *label = make_label(row, s_menu_items[i].title, 22, 15, FONT_20,
                                     i == s_menu_index ? 0xffffff : 0xc8d1dc);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, menu_item_event_cb, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)i);
        (void)label;
    }
}

static void load_menu(void)
{
    set_portrait_mode(false);
    menu_refresh();
    focus_main_screen();
}

static void load_submenu(bool motion)
{
    clear_scene();
    set_portrait_mode(!motion);
    s_scene = motion ? APP_SCENE_MOTION_MENU : APP_SCENE_REVEAL_MENU;
    set_screen_bg(0x151a1f);
    make_label(s_screen, motion ? "运动目标" : "隐显目标", 30, 24, FONT_26, 0xffffff);
    make_label(s_screen, "摇杆或C/D选择   O确认   ESC返回", 34, 72, FONT_20, 0x9fb1c1);
    if (motion) {
        make_navigation_back();
    } else {
        lv_obj_t *back = make_rect(s_screen, REVEAL_VIEW_WIDTH - 160, 16, 144, 56,
                                  0x232a31, LV_OPA_COVER, 0x404953, 2, 6);
        make_label(back, "返回", 46, 16, FONT_20, 0xffffff);
        lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(back, navigation_back_event_cb, LV_EVENT_SHORT_CLICKED, NULL);
    }

    const char *const *modes = motion ? s_motion_modes : s_reveal_modes;
    uint8_t count = motion ? 2 : 3;
    for (uint8_t i = 0; i < count; i++) {
        bool selected = i == *selected_index();
        lv_obj_t *row;
        lv_obj_t *label;
        if (motion) {
            row = make_rect(s_screen, 70, 128 + i * 78, 660, 54,
                            selected ? 0x2d5f83 : 0x232a31, LV_OPA_COVER,
                            selected ? 0x9ad7ff : 0x404953, 2, 6);
            label = make_label(row, modes[i], 22, 15, FONT_20,
                               selected ? 0xffffff : 0xc8d1dc);
        } else {
            row = make_rect(s_screen, 50, 210 + i * 140, 380, 96,
                            selected ? 0x2d5f83 : 0x232a31, LV_OPA_COVER,
                            selected ? 0x9ad7ff : 0x404953, 2, 10);
            label = make_label(row, modes[i], 24, 28, FONT_26,
                               selected ? 0xffffff : 0xc8d1dc);
        }
        (void)label;
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, menu_item_event_cb, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)i);
    }
    focus_main_screen();
}

static void return_to_motion_menu(void)
{
    load_submenu(true);
}

static void load_motion_mode(void)
{
    clear_scene();
    s_scene = APP_SCENE_MOTION_MODE;
    motion_mode_t mode = s_motion_index == 0 ? MOTION_MODE_TRAINING : MOTION_MODE_EXAM;
    motion_view_open(s_screen, mode, return_to_motion_menu);
    focus_main_screen();
}

static void return_to_reveal_menu(void)
{
    load_submenu(false);
}

static void load_reveal_mode(void)
{
    clear_scene();
    s_scene = APP_SCENE_REVEAL_MODE;
    static const reveal_mode_t modes[] = {
        REVEAL_MODE_STEP, REVEAL_MODE_LIGHT, REVEAL_MODE_SNIPER,
    };
    reveal_view_open(s_screen, modes[s_reveal_index], return_to_reveal_menu);
    focus_main_screen();
}

static bool aim_is_aligned(void)
{
    const int32_t dx = abs(s_peep_pos.x - s_front_pos.x);
    const int32_t dy = abs(s_peep_pos.y - s_front_pos.y);
    const int32_t peep_inner_r = s_peep_diam / 2 - AIM_PEEP_RING_WIDTH;
    const int32_t front_rx = AIM_FRONT_WRAP_W / 2;
    const int32_t front_ry = AIM_FRONT_WRAP_H / 2;

    return peep_inner_r >= dx + front_rx && peep_inner_r >= dy + front_ry;
}

static void aim_apply_pos(void)
{
    if (s_peep) {
        set_obj_center(s_peep, s_peep_pos.x, s_peep_pos.y, s_peep_diam, s_peep_diam);
    }
    if (s_front_sight) {
        lv_obj_set_pos(s_front_sight, s_front_pos.x - AIM_FRONT_WRAP_W / 2,
                       s_front_pos.y - AIM_FRONT_WRAP_H / 2);
    }
}

static void aim_update(void)
{
    aim_apply_pos();

    if (s_aim_linked) {
        lv_obj_set_style_text_color(s_status, lv_color_hex(AIM_COLOR_ALIGNED), 0);
        update_status("联动瞄准");
        return;
    }

    if (aim_is_aligned()) {
        lv_obj_set_style_text_color(s_status, lv_color_hex(AIM_COLOR_ALIGNED), 0);
        update_status("已瞄准");
    } else {
        lv_obj_set_style_text_color(s_status, lv_color_hex(AIM_COLOR_TEXT), 0);
        update_status("未瞄准");
    }
}

static void create_front_sight(void)
{
    s_front_sight = lv_obj_create(s_screen);
    style_plain(s_front_sight);
    lv_obj_set_size(s_front_sight, AIM_FRONT_WRAP_W, AIM_FRONT_WRAP_H);
    lv_obj_set_style_bg_opa(s_front_sight, LV_OPA_TRANSP, 0);

    lv_obj_t *image = lv_image_create(s_front_sight);
    lv_image_set_src(image, FRONT_SIGHT_IMAGE_SRC);
    lv_obj_set_pos(image, AIM_FRONT_RING_PAD, AIM_FRONT_RING_PAD);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ring = lv_line_create(s_front_sight);
    lv_line_set_points(ring, s_front_ring_points,
                       sizeof(s_front_ring_points) / sizeof(s_front_ring_points[0]));
    lv_obj_set_style_line_width(ring, AIM_FRONT_RING_WIDTH, 0);
    lv_obj_set_style_line_color(ring, lv_color_hex(0x000000), 0);
    lv_obj_set_style_line_rounded(ring, true, 0);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_SCROLLABLE);
    aim_apply_pos();
}

static lv_obj_t *create_aim_chest_target_obj(lv_obj_t *parent)
{
    lv_obj_t *target = lv_obj_create(parent);
    style_plain(target);
    lv_obj_set_size(target, AIM_TARGET_SIZE_PX, AIM_TARGET_SIZE_PX);
    lv_obj_set_style_bg_opa(target, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(target, 0, 0);
    lv_obj_set_style_pad_all(target, 0, 0);

    lv_obj_t *image = lv_image_create(target);
    lv_image_set_src(image, chest_calibration_image_src());
    lv_image_set_pivot(image, 0, 0);
    lv_image_set_scale(image, AIM_TARGET_SCALE);
    lv_obj_set_pos(image, 0, 0);
    lv_obj_set_size(image, CHEST_TARGET_SIZE_PX, CHEST_TARGET_SIZE_PX);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_SCROLLABLE);
    return target;
}

static void show_aim_fixed_target(void)
{
    if (s_aim_target) {
        return;
    }

    s_aim_target = create_aim_chest_target_obj(s_screen);
    set_obj_center(s_aim_target, AIM_FIXED_TARGET_CX, AIM_FIXED_TARGET_CY,
                   AIM_TARGET_SIZE_PX, AIM_TARGET_SIZE_PX);
    lv_obj_move_background(s_aim_target);
}

static void load_aim_scene(void)
{
    clear_scene();
    set_screen_bg(0xFFFFFF);
    s_scene = APP_SCENE_AIM;

    s_title = make_label(s_screen, "1 联动瞄准", 18, 14, FONT_24, AIM_COLOR_TEXT);
    s_status = make_label(s_screen, "未瞄准", 650, 18, FONT_20, AIM_COLOR_TEXT);
    make_label(s_screen, "摇杆移动   O显示标靶   C放大   D缩小   ESC",
               20, 448, FONT_20, AIM_COLOR_GUIDE);

    s_peep_pos.x = DISP_W / 2 - 135;
    s_peep_pos.y = DISP_H / 2 - 52;
    s_front_pos.x = DISP_W / 2;
    s_front_pos.y = DISP_H / 2;
    s_peep_diam = 150;
    s_aim_linked = false;

    create_front_sight();

    /* Rear peep is the movable/zoomable outer ring, so create it last to keep it on top. */
    s_peep = make_circle(s_screen, s_peep_pos.x, s_peep_pos.y, s_peep_diam,
                         0x245c38, LV_OPA_TRANSP, 0x050505, AIM_PEEP_RING_WIDTH);
    aim_update();
}

static void four_point_target_default(void)
{
    s_target_pos = s_four_point_defaults[s_point_index];
}

static void clamp_circle_target(void)
{
    int32_t r = ROUND_TARGET_DIAM_PX / 2;
    s_target_pos.x = clamp_i32(s_target_pos.x, r, DISP_W - r);
    s_target_pos.y = clamp_i32(s_target_pos.y, r, DISP_H - r);
}

static void clamp_chest_target(void)
{
    s_target_pos.x = clamp_i32(s_target_pos.x, 0, DISP_W - 1);
    s_target_pos.y = clamp_i32(s_target_pos.y, 0, DISP_H - 1);
}

static void target_apply_pos(void)
{
    if (!s_target) {
        return;
    }

    if (s_cal_is_chest) {
        clamp_chest_target();
        lv_obj_set_pos(s_target, s_target_pos.x - CHEST_TARGET_SIZE_PX / 2,
                       s_target_pos.y - CHEST_TARGET_SIZE_PX / 2);
    } else {
        clamp_circle_target();
        lv_obj_set_pos(s_target, s_target_pos.x - ROUND_TARGET_DIAM_PX / 2,
                       s_target_pos.y - ROUND_TARGET_DIAM_PX / 2);
    }
}

static void update_cal_status(bool force)
{
    char buf[96];
    uint32_t now = lv_tick_get();

    if (!force && s_cal_phase == CAL_PHASE_COLLECT && s_cal_is_chest &&
        now - s_last_status_tick < CHEST_STATUS_UPDATE_MS) {
        return;
    }
    s_last_status_tick = now;

    if (s_cal_phase == CAL_PHASE_COLLECT) {
        snprintf(buf, sizeof(buf), "第%u/4点  X:%ld Y:%ld",
                 (unsigned)(s_point_index + 1),
                 (long)s_target_pos.x,
                 (long)s_target_pos.y);
    } else if (s_cal_phase == CAL_PHASE_SHOW_POINTS) {
        snprintf(buf, sizeof(buf), "已显示保存点   O计算");
    } else {
        snprintf(buf, sizeof(buf), "O重置   ESC");
    }
    update_status(buf);
}

static void draw_round_target(void)
{
    s_target = make_circle(s_screen, s_target_pos.x, s_target_pos.y, ROUND_TARGET_DIAM_PX,
                           0x000000, LV_OPA_COVER, 0x000000, 0);
}

static lv_obj_t *create_chest_target_obj(lv_obj_t *parent)
{
    const int32_t size = CHEST_TARGET_SIZE_PX;
    lv_obj_t *target = lv_obj_create(parent);
    style_plain(target);
    lv_obj_set_size(target, size, size);
    lv_obj_set_style_bg_opa(target, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(target, 0, 0);
    lv_obj_set_style_pad_all(target, 0, 0);

    lv_obj_t *image = lv_image_create(target);
    lv_image_set_src(image, chest_calibration_image_src());
    lv_obj_set_pos(image, 0, 0);
    lv_obj_set_size(image, CHEST_TARGET_IMG_W, CHEST_TARGET_IMG_H);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_SCROLLABLE);

    return target;
}

static void draw_chest_target(void)
{
    s_target = create_chest_target_obj(s_screen);

    target_apply_pos();
}

static void create_cal_base(bool chest)
{
    clear_scene();
    set_screen_bg(chest ? 0x161c26 : 0xFFFFFF);
    s_scene = chest ? APP_SCENE_CAL_CHEST : APP_SCENE_CAL_CIRCLE;
    s_cal_is_chest = chest;

    s_title = make_label(s_screen, chest ? "3 胸环靶四点校准" : "2 圆靶四点校准",
                         18, 16, FONT_24, chest ? 0xffffff : 0x17202a);
    s_status = make_label(s_screen, "", 430, 18, FONT_20, chest ? 0xffffff : 0x17202a);
    make_label(s_screen, "A右  B左  C上  D下  O确认  ESC",
               20, 446, FONT_20, chest ? 0xdde7ef : 0x34414d);

    if (chest) {
        draw_chest_target();
    } else {
        draw_round_target();
    }
    target_apply_pos();
    update_cal_status(true);
}

static void load_cal_scene(bool chest)
{
    s_point_index = 0;
    s_cal_phase = CAL_PHASE_COLLECT;
    s_cal_is_chest = chest;
    for (uint8_t i = 0; i < 4; i++) {
        s_saved_points[i].x = 0;
        s_saved_points[i].y = 0;
    }
    four_point_target_default();
    create_cal_base(chest);
}

static void mark_saved_point(point_i_t p, uint8_t idx)
{
    if (s_cal_is_chest) {
        make_circle(s_screen, p.x, p.y, 16, 0xffffff, LV_OPA_COVER, 0xffffff, 0);
        make_circle(s_screen, p.x, p.y, 9, 0x111111, LV_OPA_COVER, 0x111111, 0);
    } else {
        make_circle(s_screen, p.x, p.y, 18, 0x1f4e79, LV_OPA_COVER, 0x1f4e79, 0);
        make_circle(s_screen, p.x, p.y, 9, 0xffffff, LV_OPA_COVER, 0xffffff, 0);
    }

    char label_buf[4];
    snprintf(label_buf, sizeof(label_buf), "%u", (unsigned)(idx + 1));
    lv_obj_t *label = make_label(s_screen, label_buf, p.x + 12, p.y - 18,
                                 FONT_14, s_cal_is_chest ? 0xffffff : 0x17202a);
    (void)label;
}

static void show_saved_points(void)
{
    clear_scene();
    set_screen_bg(s_cal_is_chest ? 0x161c26 : 0xFFFFFF);
    s_title = make_label(s_screen, s_cal_is_chest ? "3 已保存胸环中心" : "2 已保存圆靶点位",
                         18, 16, FONT_24, s_cal_is_chest ? 0xffffff : 0x17202a);
    s_status = make_label(s_screen, "", 500, 18, FONT_20, s_cal_is_chest ? 0xffffff : 0x17202a);
    make_label(s_screen, "O计算   ESC", 20, 446, FONT_20,
               s_cal_is_chest ? 0xdde7ef : 0x34414d);

    for (uint8_t i = 0; i < 4; i++) {
        mark_saved_point(s_saved_points[i], i);
    }
    s_cal_phase = CAL_PHASE_SHOW_POINTS;
    update_cal_status(true);
}

static void show_score(void)
{
    const calibration_result_t result = calibration_score_compute(s_saved_points);
    char diameter[24];
    char max_error[24];
    char point_error[3][24];
    calibration_format_mm(diameter, sizeof(diameter), result.diameter_mm);
    calibration_format_mm(max_error, sizeof(max_error), result.max_dispersion_mm);
    for (uint8_t i = 0; i < 3; i++) {
        calibration_format_mm(point_error[i], sizeof(point_error[i]),
                              result.point_error_mm[i]);
    }

    clear_scene();
    const bool chest = s_cal_is_chest;
    const uint32_t primary = chest ? 0xffffff : 0x17202a;
    const uint32_t secondary = chest ? 0xdde7ef : 0x34414d;
    const uint32_t footer = chest ? 0x9fb1c1 : 0x52616d;
    set_screen_bg(chest ? 0x111820 : 0xffffff);
    s_title = make_label(s_screen, "校准结果", 28, 24, FONT_26, primary);

    char line[96];
    snprintf(line, sizeof(line), "%s  %s",
             calibration_grade_text(result.grade), diameter);
    const lv_font_t *score_font = app_assets_score_font();
    make_label(s_screen, line, 56, 92, score_font ? score_font : FONT_26, primary);

    snprintf(line, sizeof(line), "最大分散误差：%s", max_error);
    make_label(s_screen, line, 70, 194, FONT_26, primary);
    for (uint8_t i = 0; i < 3; i++) {
        snprintf(line, sizeof(line), "第%u点误差：%s",
                 (unsigned)(i + 2U), point_error[i]);
        make_label(s_screen, line, 70, 252 + i * 40, FONT_20, secondary);
    }
    make_label(s_screen, "O重置   ESC", 70, 408, FONT_20, footer);
    s_cal_phase = CAL_PHASE_SHOW_RESULT;
    update_cal_status(true);
}

static void save_current_point(void)
{
    s_saved_points[s_point_index] = s_target_pos;
    ESP_LOGI(TAG, "Saved point %u: x=%ld y=%ld",
             (unsigned)(s_point_index + 1), (long)s_target_pos.x, (long)s_target_pos.y);

    if (s_point_index < 3) {
        s_point_index++;
        four_point_target_default();
        target_apply_pos();
        update_cal_status(true);
    } else {
        show_saved_points();
    }
}

static void move_target(int32_t dx, int32_t dy)
{
    s_target_pos.x += dx;
    s_target_pos.y += dy;
    target_apply_pos();
    update_cal_status(false);
}

static void enter_selected_menu_item(void)
{
    app_scene_t next_scene = s_menu_items[s_menu_index].scene;
    if (next_scene == APP_SCENE_AIM) {
        load_aim_scene();
    } else if (next_scene == APP_SCENE_CAL_CIRCLE) {
        load_cal_scene(false);
    } else if (next_scene == APP_SCENE_CAL_CHEST) {
        load_cal_scene(true);
    } else if (next_scene == APP_SCENE_MOTION_MENU) {
        load_submenu(true);
    } else if (next_scene == APP_SCENE_REVEAL_MENU) {
        load_submenu(false);
    }
}

static void menu_item_event_cb(lv_event_t *e)
{
    *selected_index() = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    handle_navigation_key(LV_KEY_ENTER);
}

static uint32_t normalize_menu_key(uint32_t key)
{
    switch (key) {
    case REMOTE_KEY_LOOKBON_JOY_UP:
        if (s_portrait_mode) {
            return LV_KEY_LEFT;
        }
        return LV_KEY_UP;
    case REMOTE_KEY_LOOKBON_JOY_RIGHT:
        if (s_portrait_mode) {
            return LV_KEY_UP;
        }
        return LV_KEY_RIGHT;
    case REMOTE_KEY_LOOKBON_JOY_DOWN:
        if (s_portrait_mode) {
            return LV_KEY_RIGHT;
        }
        return LV_KEY_DOWN;
    case REMOTE_KEY_LOOKBON_JOY_LEFT:
        if (s_portrait_mode) {
            return LV_KEY_DOWN;
        }
        return LV_KEY_LEFT;
    case REMOTE_KEY_LOOKBON_BTN_C:
        return LV_KEY_UP;
    case REMOTE_KEY_LOOKBON_BTN_D:
        return LV_KEY_DOWN;
    case REMOTE_KEY_LOOKBON_BTN_B:
        return LV_KEY_LEFT;
    case REMOTE_KEY_LOOKBON_BTN_A:
        return LV_KEY_RIGHT;
    case REMOTE_KEY_LOOKBON_BTN_O:
        return LV_KEY_ENTER;
    case REMOTE_KEY_LOOKBON_BTN_BACK:
        return LV_KEY_ESC;
    default:
        return key;
    }
}

static uint32_t normalize_aim_key(uint32_t key)
{
    switch (key) {
    case REMOTE_KEY_LOOKBON_JOY_UP:
        return LV_KEY_UP;
    case REMOTE_KEY_LOOKBON_JOY_DOWN:
        return LV_KEY_DOWN;
    case REMOTE_KEY_LOOKBON_JOY_LEFT:
        return LV_KEY_LEFT;
    case REMOTE_KEY_LOOKBON_JOY_RIGHT:
        return LV_KEY_RIGHT;
    case REMOTE_KEY_LOOKBON_BTN_C:
        return LV_KEY_NEXT;
    case REMOTE_KEY_LOOKBON_BTN_D:
        return LV_KEY_PREV;
    case REMOTE_KEY_LOOKBON_BTN_O:
        return LV_KEY_ENTER;
    case REMOTE_KEY_LOOKBON_BTN_BACK:
        return LV_KEY_ESC;
    default:
        return key;
    }
}

static uint32_t normalize_cal_key(uint32_t key)
{
    switch (key) {
    case REMOTE_KEY_LOOKBON_JOY_UP:
    case REMOTE_KEY_LOOKBON_BTN_C:
        return LV_KEY_UP;
    case REMOTE_KEY_LOOKBON_JOY_DOWN:
    case REMOTE_KEY_LOOKBON_BTN_D:
        return LV_KEY_DOWN;
    case REMOTE_KEY_LOOKBON_JOY_LEFT:
    case REMOTE_KEY_LOOKBON_BTN_B:
        return LV_KEY_LEFT;
    case REMOTE_KEY_LOOKBON_JOY_RIGHT:
    case REMOTE_KEY_LOOKBON_BTN_A:
        return LV_KEY_RIGHT;
    case REMOTE_KEY_LOOKBON_BTN_O:
        return LV_KEY_ENTER;
    case REMOTE_KEY_LOOKBON_BTN_BACK:
        return LV_KEY_ESC;
    default:
        return key;
    }
}

static uint32_t normalize_scene_key(uint32_t key)
{
    if (is_navigation_scene()) {
        return normalize_menu_key(key);
    }
    if (s_scene == APP_SCENE_AIM) {
        return normalize_aim_key(key);
    }
    return normalize_cal_key(key);
}

static void handle_navigation_key(uint32_t key)
{
    if (s_scene == APP_SCENE_REVEAL_MODE) {
        if (key == LV_KEY_ESC) {
            return_to_reveal_menu();
        } else if (key == LV_KEY_ENTER) {
            reveal_view_confirm();
        }
        return;
    }
    if (s_scene == APP_SCENE_MOTION_MODE) {
        if (key == LV_KEY_ESC) {
            return_to_motion_menu();
        } else if (key == LV_KEY_ENTER) {
            motion_view_confirm();
        }
        return;
    }

    bool main_menu = s_scene == APP_SCENE_MENU;
    bool motion = s_scene == APP_SCENE_MOTION_MENU;
    uint8_t count = main_menu ? sizeof(s_menu_items) / sizeof(s_menu_items[0]) : (motion ? 2 : 3);
    uint8_t *index = selected_index();

    if (key == LV_KEY_ENTER) {
        if (main_menu) {
            enter_selected_menu_item();
        } else if (motion) {
            load_motion_mode();
        } else {
            load_reveal_mode();
        }
        return;
    }
    if (key == LV_KEY_ESC) {
        if (!main_menu) {
            load_menu();
        }
        return;
    }
    if (key == LV_KEY_UP || key == LV_KEY_PREV || key == LV_KEY_LEFT) {
        *index = (*index + count - 1) % count;
    } else if (key == LV_KEY_DOWN || key == LV_KEY_NEXT || key == LV_KEY_RIGHT) {
        *index = (*index + 1) % count;
    } else {
        return;
    }
    if (main_menu) {
        menu_refresh();
    } else {
        load_submenu(motion);
    }
}

static void handle_aim_key(uint32_t key)
{
    int32_t step = AIM_MOVE_STEP_PX;
    if (key == LV_KEY_UP) {
        s_peep_pos.y -= step;
        if (s_aim_linked) {
            s_front_pos.y -= step;
        }
    } else if (key == LV_KEY_DOWN) {
        s_peep_pos.y += step;
        if (s_aim_linked) {
            s_front_pos.y += step;
        }
    } else if (key == LV_KEY_LEFT) {
        s_peep_pos.x -= step;
        if (s_aim_linked) {
            s_front_pos.x -= step;
        }
    } else if (key == LV_KEY_RIGHT) {
        s_peep_pos.x += step;
        if (s_aim_linked) {
            s_front_pos.x += step;
        }
    } else if (key == LV_KEY_NEXT) {
        s_peep_diam += AIM_PEEP_STEP;
    } else if (key == LV_KEY_PREV) {
        s_peep_diam -= AIM_PEEP_STEP;
    } else if (key == LV_KEY_ENTER) {
        s_aim_linked = true;
        show_aim_fixed_target();
    } else if (key == LV_KEY_ESC) {
        load_menu();
        return;
    }

    s_peep_pos.x = clamp_i32(s_peep_pos.x, 0, DISP_W);
    s_peep_pos.y = clamp_i32(s_peep_pos.y, 0, DISP_H);
    s_peep_diam = clamp_i32(s_peep_diam, AIM_PEEP_MIN_DIAM, AIM_PEEP_MAX_DIAM);
    aim_update();
}

static void handle_cal_key(uint32_t key)
{
    if (key == LV_KEY_ESC) {
        load_menu();
        return;
    }

    if (s_cal_phase == CAL_PHASE_SHOW_POINTS) {
        if (key == LV_KEY_ENTER) {
            show_score();
        }
        return;
    }

    if (s_cal_phase == CAL_PHASE_SHOW_RESULT) {
        if (key == LV_KEY_ENTER) {
            load_cal_scene(s_cal_is_chest);
        }
        return;
    }

    int32_t step = CAL_MOVE_STEP_PX;
    if (key == LV_KEY_NEXT || key == LV_KEY_PREV) {
        step = FAST_MOVE_STEP_PX;
    }

    switch (key) {
    case LV_KEY_UP:
        move_target(0, -step);
        break;
    case LV_KEY_DOWN:
        move_target(0, step);
        break;
    case LV_KEY_LEFT:
        move_target(-step, 0);
        break;
    case LV_KEY_RIGHT:
        move_target(step, 0);
        break;
    case LV_KEY_ENTER:
        save_current_point();
        break;
    default:
        break;
    }
}

static void screen_key_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_KEY) {
        return;
    }

    uint32_t key = lv_event_get_key(e);
    lv_indev_t *indev = lv_indev_active();
    if (indev && lv_indev_get_state(indev) == LV_INDEV_STATE_RELEASED) {
        return;
    }
    key = normalize_scene_key(key);

    if (is_navigation_scene()) {
        if (key == LV_KEY_ENTER || key == LV_KEY_ESC) {
            if (indev && lv_indev_get_type(indev) == LV_INDEV_TYPE_KEYPAD) {
                lv_indev_wait_release(indev);
            }
        }
        handle_navigation_key(key);
    } else if (s_scene == APP_SCENE_AIM) {
        handle_aim_key(key);
    } else if (s_scene == APP_SCENE_CAL_CIRCLE || s_scene == APP_SCENE_CAL_CHEST) {
        handle_cal_key(key);
    }
}

static void screen_pointer_event_cb(lv_event_t *e)
{
    if (is_navigation_scene()) {
        return;
    }

    if (s_scene != APP_SCENE_AIM && s_cal_phase != CAL_PHASE_COLLECT) {
        return;
    }

    lv_indev_t *indev = lv_event_get_indev(e);
    if (indev == NULL) {
        return;
    }

    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (s_scene == APP_SCENE_AIM) {
        const int32_t old_x = s_peep_pos.x;
        const int32_t old_y = s_peep_pos.y;
        s_peep_pos.x = clamp_i32(p.x, 0, DISP_W);
        s_peep_pos.y = clamp_i32(p.y, 0, DISP_H);
        if (s_aim_linked) {
            s_front_pos.x += s_peep_pos.x - old_x;
            s_front_pos.y += s_peep_pos.y - old_y;
        }
        aim_update();
    } else {
        s_target_pos.x = clamp_i32(p.x, 0, DISP_W - 1);
        s_target_pos.y = clamp_i32(p.y, 0, DISP_H - 1);
        target_apply_pos();
        update_cal_status(false);
    }
}

void shooting_app_start(lv_display_t *disp)
{
    s_disp = disp;
    (void)s_disp;

    if (s_screen) {
        motion_view_close();
        reveal_view_close();
        lv_obj_delete(s_screen);
        s_screen = NULL;
    }

    s_screen = lv_obj_create(NULL);
    lv_obj_set_size(s_screen, DISP_W, DISP_H);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_screen, screen_key_event_cb, LV_EVENT_KEY, NULL);
    lv_obj_add_event_cb(s_screen, screen_pointer_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_screen, screen_pointer_event_cb, LV_EVENT_PRESSING, NULL);
    focus_main_screen();

    s_menu_index = 0;
    s_motion_index = 0;
    s_reveal_index = 0;
    s_portrait_mode = false;
    load_menu();
    lv_scr_load(s_screen);
    focus_main_screen();
}
