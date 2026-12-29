#include "reveal_view.h"

#include "assets_init.h"
#include "esp_random.h"
#include "esp_log.h"
#include "esp_timer.h"

#define VIEW_W REVEAL_VIEW_WIDTH
#define VIEW_H REVEAL_VIEW_HEIGHT
#define RETURN_ZONE_H 64
#define TIMER_PERIOD_MS 20
#define SNIPER_W 52
#define SNIPER_H 104
#define SNIPER_LEFT_X 16
#define SNIPER_RIGHT_X 256
#define SNIPER_TOP_MIN 88
#define SNIPER_X_SPAN 152
#define SNIPER_Y_SPAN 513
#if LV_COLOR_DEPTH == 16
#define PREPARED_COLOR_FORMAT LV_COLOR_FORMAT_RGB565
#else
#define PREPARED_COLOR_FORMAT LV_COLOR_FORMAT_XRGB8888
#endif

static const char *TAG = "reveal_view";
static const char *const prompts[] = {
    "向第一地段前进", "向2号地线前进", "向3号地线前进",
};

static reveal_flow_t s_flow;
static reveal_frame_t s_last_frame;
static reveal_asset_t s_loaded_asset;
static lv_timer_t *s_timer;
static lv_obj_t *s_root;
static lv_obj_t *s_message;
static lv_obj_t *s_hint;
static lv_obj_t *s_image;
static lv_obj_t *s_start_button;
static lv_obj_t *s_back_button;
static lv_obj_t *s_back_label;
static const lv_font_t *s_countdown_font;
static void (*s_return_cb)(void);
static lv_draw_buf_t *s_prepared[REVEAL_ASSET_PORTRAIT + 1];

static uint64_t now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000U;
}

static const char *asset_path(reveal_asset_t asset)
{
    switch (asset) {
    case REVEAL_ASSET_HALF: return APP_ASSET_REVEAL_HALF;
    case REVEAL_ASSET_CHEST: return APP_ASSET_REVEAL_CHEST;
    case REVEAL_ASSET_HEAD: return APP_ASSET_REVEAL_HEAD;
    case REVEAL_ASSET_PORTRAIT: return APP_ASSET_REVEAL_PORTRAIT;
    default: return NULL;
    }
}

const void *reveal_view_asset_src(reveal_asset_t asset)
{
    if (asset > REVEAL_ASSET_NONE && asset <= REVEAL_ASSET_PORTRAIT &&
        s_prepared[asset] != NULL) {
        return (const void *)s_prepared[asset];
    }
    return asset_path(asset);
}

static bool asset_prepare_eligible(reveal_asset_t asset)
{
    return asset == REVEAL_ASSET_HALF || asset == REVEAL_ASSET_CHEST ||
           asset == REVEAL_ASSET_HEAD;
}

static void prepare_fullscreen_asset(reveal_asset_t asset)
{
    if (!s_root || !asset_prepare_eligible(asset) || s_prepared[asset] != NULL) {
        return;
    }
    const char *path = asset_path(asset);
    lv_image_header_t header;
    if (lv_image_decoder_get_info(path, &header) != LV_RESULT_OK ||
        header.w == 0 || header.h == 0) {
        return;
    }

    lv_draw_buf_t *buf = lv_draw_buf_create(VIEW_W, VIEW_H, PREPARED_COLOR_FORMAT, 0);
    if (!buf) {
        return;
    }

    lv_obj_t *canvas = lv_obj_create(s_root);
    lv_obj_remove_style_all(canvas);
    lv_obj_clear_flag(canvas, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(canvas, 0, 0);
    lv_obj_set_size(canvas, VIEW_W, VIEW_H);
    lv_obj_set_style_bg_color(canvas, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(canvas, LV_OPA_COVER, 0);

    lv_obj_t *image = lv_image_create(canvas);
    lv_image_set_src(image, path);
    lv_obj_set_pos(image, 0, 0);
    lv_obj_set_size(image, VIEW_W, VIEW_H);
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_SCROLLABLE);

    lv_result_t result = lv_snapshot_take_to_draw_buf(canvas, PREPARED_COLOR_FORMAT, buf);
    lv_obj_delete(canvas);
    if (result != LV_RESULT_OK) {
        lv_draw_buf_destroy(buf);
        return;
    }
    s_prepared[asset] = buf;
}

static bool asset_available(reveal_asset_t asset)
{
    lv_image_header_t header;
    return lv_image_decoder_get_info(asset_path(asset), &header) == LV_RESULT_OK &&
           header.w > 0 && header.h > 0;
}

static void set_visible(lv_obj_t *obj, bool visible)
{
    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void show_message(const char *text, const lv_font_t *font)
{
    lv_obj_set_style_text_font(s_message, font, 0);
    lv_label_set_text(s_message, text);
    lv_obj_align(s_message, LV_ALIGN_CENTER, 0, 0);
    set_visible(s_message, true);
}

static void back_button_visible(bool visible)
{
    lv_obj_set_style_bg_opa(s_back_button, visible ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    set_visible(s_back_label, visible);
}

static void stop_timer(void)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
}

static void show_error(const char *message)
{
    stop_timer();
    reveal_flow_cancel(&s_flow);
    set_visible(s_image, false);
    set_visible(s_start_button, false);
    set_visible(s_hint, false);
    back_button_visible(true);
    show_message(message, app_assets_font_26());
    ESP_LOGW(TAG, "Reveal preview unavailable");
}

static bool show_image(reveal_asset_t asset)
{
    if (asset != s_loaded_asset) {
        lv_image_header_t header;
        const void *src = reveal_view_asset_src(asset);
        if (lv_image_decoder_get_info(src, &header) != LV_RESULT_OK ||
            header.w == 0 || header.h == 0) {
            return false;
        }
        lv_image_set_src(s_image, src);
        if (asset == REVEAL_ASSET_PORTRAIT) {
            lv_obj_set_size(s_image, SNIPER_W, SNIPER_H);
            lv_image_set_inner_align(s_image, LV_IMAGE_ALIGN_STRETCH);
        } else {
            if (asset != REVEAL_ASSET_CHEST && header.h <= header.w) {
                return false;
            }
            lv_obj_set_size(s_image, VIEW_W, VIEW_H);
            lv_image_set_inner_align(s_image, LV_IMAGE_ALIGN_STRETCH);
        }
        s_loaded_asset = asset;
    }

    if (asset == REVEAL_ASSET_PORTRAIT) {
        int32_t x = (esp_random() & 1U) ? SNIPER_RIGHT_X : SNIPER_LEFT_X;
        x += (int32_t)(esp_random() % SNIPER_X_SPAN);
        int32_t y = SNIPER_TOP_MIN + (int32_t)(esp_random() % SNIPER_Y_SPAN);
        lv_obj_align(s_image, LV_ALIGN_TOP_LEFT, x, y);
    } else {
        lv_obj_align(s_image, LV_ALIGN_TOP_LEFT, 0, 0);
    }
    set_visible(s_image, true);
    return true;
}

static void render_frame(reveal_frame_t frame)
{
    if (frame.phase == REVEAL_PHASE_RETURN) {
        void (*return_cb)(void) = s_return_cb;
        reveal_view_close();
        if (return_cb) {
            return_cb();
        }
        return;
    }
    if (frame.phase == REVEAL_PHASE_INACTIVE ||
        (frame.phase == s_last_frame.phase && frame.stage == s_last_frame.stage &&
         frame.appearance == s_last_frame.appearance && frame.seconds == s_last_frame.seconds &&
         frame.asset == s_last_frame.asset)) {
        return;
    }

    bool phase_changed = frame.phase != s_last_frame.phase;
    s_last_frame = frame;
    if (phase_changed) {
        set_visible(s_message, false);
        set_visible(s_image, false);
        set_visible(s_start_button, false);
        set_visible(s_hint, false);
        back_button_visible(frame.phase != REVEAL_PHASE_BLACK &&
                            frame.phase != REVEAL_PHASE_IMAGE);
    }

    switch (frame.phase) {
    case REVEAL_PHASE_WAIT:
        show_message(s_flow.mode == REVEAL_MODE_SNIPER ? "开始" : prompts[0],
                     app_assets_font_26());
        set_visible(s_start_button, true);
        set_visible(s_hint, true);
        break;
    case REVEAL_PHASE_PROMPT:
        show_message(prompts[frame.stage], app_assets_font_26());
        if (s_flow.mode == REVEAL_MODE_LIGHT) {
            prepare_fullscreen_asset(frame.stage == 1 ? REVEAL_ASSET_CHEST : REVEAL_ASSET_HEAD);
        }
        break;
    case REVEAL_PHASE_COUNTDOWN:
        lv_obj_set_style_text_font(s_message, s_countdown_font, 0);
        lv_label_set_text_fmt(s_message, "%u", (unsigned)frame.seconds);
        lv_obj_align(s_message, LV_ALIGN_CENTER, 0, 0);
        set_visible(s_message, true);
        break;
    case REVEAL_PHASE_IMAGE:
        if (!show_image(frame.asset)) {
            show_error("素材读取失败，可返回");
        }
        break;
    case REVEAL_PHASE_BLACK:
        /* The upper-right touch return region stays active but transparent. */
        break;
    case REVEAL_PHASE_END:
        show_message("结束", app_assets_font_26());
        break;
    default:
        break;
    }
}

static void timer_cb(lv_timer_t *timer)
{
    if (timer == s_timer && s_root) {
        render_frame(reveal_flow_frame(&s_flow, now_ms()));
    }
}

void reveal_view_confirm(void)
{
    if (!s_root || !reveal_flow_start(&s_flow, now_ms())) {
        return;
    }
    s_timer = lv_timer_create(timer_cb, TIMER_PERIOD_MS, NULL);
    if (!s_timer) {
        show_error("定时器创建失败，可返回");
        return;
    }
    render_frame(reveal_flow_frame(&s_flow, now_ms()));
}

static void start_event_cb(lv_event_t *event)
{
    (void)event;
    reveal_view_confirm();
}

static void back_event_cb(lv_event_t *event)
{
    (void)event;
    if (s_return_cb) {
        s_return_cb();
    }
}

static lv_obj_t *make_button(int32_t x, int32_t y, int32_t width, int32_t height,
                             const char *text, lv_event_cb_t event_cb, lv_obj_t **label_out)
{
    lv_obj_t *button = lv_obj_create(s_root);
    lv_obj_remove_style_all(button);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(button, x, y);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x232a31), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(button, event_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, app_assets_font_20(), 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);
    if (label_out) {
        *label_out = label;
    }
    return button;
}

void reveal_view_open(lv_obj_t *parent, reveal_mode_t mode, void (*return_cb)(void))
{
    reveal_view_close();
    reveal_flow_init(&s_flow, mode);
    s_return_cb = return_cb;
    s_last_frame = (reveal_frame_t) { .phase = REVEAL_PHASE_INACTIVE };
    s_loaded_asset = REVEAL_ASSET_NONE;

    s_root = lv_obj_create(parent);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, VIEW_W, VIEW_H);
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);

    s_message = lv_label_create(s_root);
    lv_obj_set_style_text_color(s_message, lv_color_white(), 0);
    s_image = lv_image_create(s_root);
    lv_obj_clear_flag(s_image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_image, LV_OBJ_FLAG_SCROLLABLE);
    s_hint = lv_label_create(s_root);
    lv_obj_set_style_text_font(s_hint, app_assets_font_20(), 0);
    lv_obj_set_style_text_color(s_hint, lv_color_white(), 0);
    lv_label_set_text(s_hint, "当前为占位素材  ·  ESC或右上角返回");
    lv_obj_align(s_hint, LV_ALIGN_BOTTOM_MID, 0, -24);

    s_start_button = make_button((VIEW_W - 200) / 2, 520, 200, 64,
                                 "O 确认", start_event_cb, NULL);
    s_back_button = make_button(VIEW_W - 160, 0, 160, RETURN_ZONE_H,
                                "返回", back_event_cb, &s_back_label);

    if (mode == REVEAL_MODE_SNIPER) {
        if (!asset_available(REVEAL_ASSET_PORTRAIT)) {
            show_error("头像素材读取失败，可返回");
            return;
        }
    } else {
        s_countdown_font = app_assets_countdown_font();
        if (!s_countdown_font) {
            show_error("大字号加载失败，可返回");
            return;
        }
        if (!asset_available(REVEAL_ASSET_HALF) ||
            (mode == REVEAL_MODE_LIGHT &&
             (!asset_available(REVEAL_ASSET_CHEST) || !asset_available(REVEAL_ASSET_HEAD)))) {
            show_error("素材读取失败，可返回");
            return;
        }
    }
    render_frame(reveal_flow_frame(&s_flow, now_ms()));
    if (mode != REVEAL_MODE_SNIPER) {
        prepare_fullscreen_asset(REVEAL_ASSET_HALF);
    }
}

void reveal_view_close(void)
{
    stop_timer();
    reveal_flow_cancel(&s_flow);
    s_return_cb = NULL;
    if (s_root) {
        lv_obj_delete(s_root);
        s_root = NULL;
    }
    s_message = NULL;
    s_hint = NULL;
    s_image = NULL;
    s_start_button = NULL;
    s_back_button = NULL;
    s_back_label = NULL;
}
