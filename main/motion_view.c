#include "motion_view.h"

#include "assets_init.h"
#include "remote_hid.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "src/draw/lv_image_decoder_private.h"
#include <stdlib.h>

#define SCREEN_W 800
#define SCREEN_H 480
#define FIELD_W 760
#define FIELD_H 360
#define TARGET_W 75
#define TARGET_H 160
#define UPDATE_MS 20
#define HIT_MIN_X (-(int32_t)TARGET_W)
#define HIT_MAX_X ((int32_t)FIELD_W)
#define HIT_TABLE_COUNT ((uint32_t)(HIT_MAX_X - HIT_MIN_X + 1))
#define HIT_TABLE_BYTES ((HIT_TABLE_COUNT + 7U) / 8U)

static const char *TAG = "motion_view";
static motion_flow_t s_flow;
static motion_frame_t s_last_frame;
static lv_timer_t *s_timer;
static lv_obj_t *s_root;
static lv_obj_t *s_target;
static lv_obj_t *s_reticle;
static lv_obj_t *s_status;
static lv_obj_t *s_message;
static lv_obj_t *s_confirm_label;
static lv_obj_t *s_confirm_button;
static int32_t s_last_x;
static uint32_t s_last_exam_shots;
static uint8_t s_hit_table[HIT_TABLE_BYTES];
static void (*s_return_cb)(void);

static uint64_t now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000U;
}

static lv_obj_t *plain_rect(lv_obj_t *parent, int32_t x, int32_t y,
                            int32_t width, int32_t height, uint32_t color)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    return obj;
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text,
                            const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

static void set_visible(lv_obj_t *obj, bool visible)
{
    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void stop_timer(void)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
}

static void set_message(const char *text)
{
    lv_label_set_text(s_message, text);
    lv_obj_align(s_message, LV_ALIGN_CENTER, 0, 0);
    set_visible(s_message, true);
}

static const char *result_text(bool hit)
{
    return hit ? "命中" : "脱靶";
}

static void show_result(void)
{
    if (s_flow.mode == MOTION_MODE_TRAINING) {
        motion_training_result_t result = motion_training_result(&s_flow.training_score);
        lv_label_set_text_fmt(s_message,
                             "训练结果\n\n第1趟    %s\n第2趟    %s\n第3趟    %s\n"
                             "第4趟    %s\n第5趟    %s\n\n本轮结果    %s",
                             result_text(result.pass_hit[0]), result_text(result.pass_hit[1]),
                             result_text(result.pass_hit[2]), result_text(result.pass_hit[3]),
                             result_text(result.pass_hit[4]), result.any_hit ? "有效命中" : "脱靶");
    } else {
        const motion_exam_result_t *result = &s_flow.exam_score;
        lv_label_set_text_fmt(s_message, "考试结果\n\n总射击次数    %lu\n命中发数    %lu\n脱靶发数    %lu",
                             (unsigned long)result->shots, (unsigned long)result->hits,
                             (unsigned long)result->misses);
    }
    lv_obj_align(s_message, LV_ALIGN_CENTER, 0, 0);
    set_visible(s_message, true);
}

static bool load_target_alpha(void)
{
    lv_image_decoder_dsc_t decoder = { 0 };
    if (lv_image_decoder_open(&decoder, APP_ASSET_MOTION_RUNNER, NULL) != LV_RESULT_OK) {
        return false;
    }

    const lv_draw_buf_t *buf = decoder.decoded;
    bool valid = buf && buf->header.w && buf->header.h &&
                 (buf->header.cf == LV_COLOR_FORMAT_ARGB8888 ||
                  buf->header.cf == LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED);
    if (valid) {
        /* The current sprite is 160x160. Match CONTAIN for future aspect ratios. */
        uint32_t w = buf->header.w;
        uint32_t h = buf->header.h;
        uint32_t fit_w = TARGET_W;
        uint32_t fit_h = TARGET_H;
        if (w * TARGET_H > h * TARGET_W) {
            fit_h = h * TARGET_W / w;
        } else {
            fit_w = w * TARGET_H / h;
        }
        valid = fit_w > 0 && fit_h > 0;
        if (valid) {
            uint8_t *band = malloc((size_t)TARGET_W * MOTION_MARKER_HEIGHT);
            if (!band) {
                valid = false;
            } else {
                uint32_t left = (TARGET_W - fit_w) / 2U;
                uint32_t top = (TARGET_H - fit_h) / 2U;
                for (uint32_t row = 0; row < MOTION_MARKER_HEIGHT; row++) {
                    uint8_t *dst = band + row * TARGET_W;
                    for (uint32_t x = 0; x < TARGET_W; x++) {
                        dst[x] = 0;
                    }
                    int32_t box_y = (int32_t)(TARGET_H / 2U) - (int32_t)MOTION_MARKER_TOP +
                                    (int32_t)row;
                    if (box_y < (int32_t)top || box_y >= (int32_t)(top + fit_h)) {
                        continue;
                    }
                    uint32_t source_y = (uint32_t)(box_y - (int32_t)top) * h / fit_h;
                    for (uint32_t x = left; x < left + fit_w; x++) {
                        uint32_t source_x = (x - left) * w / fit_w;
                        const lv_color32_t *pixel = lv_draw_buf_goto_xy(buf, source_x, source_y);
                        dst[x] = pixel->alpha;
                    }
                }
                for (uint32_t i = 0; i < HIT_TABLE_BYTES; i++) {
                    s_hit_table[i] = 0;
                }
                for (int32_t target_x = HIT_MIN_X; target_x <= HIT_MAX_X; target_x++) {
                    if (motion_alpha_hit(band, TARGET_W, MOTION_MARKER_HEIGHT,
                                         target_x, FIELD_W / 2)) {
                        uint32_t index = (uint32_t)(target_x - HIT_MIN_X);
                        s_hit_table[index >> 3] |= (uint8_t)(1U << (index & 7U));
                    }
                }
                free(band);
            }
        }
    }
    lv_image_decoder_close(&decoder);
    return valid;
}

static bool target_hits_marker(int32_t target_x)
{
    if (target_x < HIT_MIN_X || target_x > HIT_MAX_X) {
        return false;
    }
    uint32_t index = (uint32_t)(target_x - HIT_MIN_X);
    return (s_hit_table[index >> 3] & (uint8_t)(1U << (index & 7U))) != 0;
}

static void show_error(const char *message)
{
    stop_timer();
    motion_flow_cancel(&s_flow);
    set_visible(s_target, false);
    set_visible(s_reticle, false);
    set_visible(s_confirm_button, false);
    lv_label_set_text(s_status, "运动目标不可用");
    set_message(message);
    ESP_LOGW(TAG, "Motion page unavailable");
}

static void make_reticle(lv_obj_t *field)
{
    const int32_t cx = FIELD_W / 2;
    const int32_t cy = FIELD_H / 2;
    const uint32_t ink = 0x172223;
    s_reticle = plain_rect(field, 0, 0, FIELD_W, FIELD_H, 0);
    lv_obj_set_style_bg_opa(s_reticle, LV_OPA_TRANSP, 0);

    plain_rect(s_reticle, cx - 172, cy, 151, 2, ink);
    plain_rect(s_reticle, cx + 21, cy, 151, 2, ink);
    plain_rect(s_reticle, cx - 1, cy + 12, 2, 110, ink);
    for (int32_t offset = 22; offset <= 132; offset += 22) {
        plain_rect(s_reticle, cx - offset, cy - 5, 2, 12, ink);
        plain_rect(s_reticle, cx + offset, cy - 5, 2, 12, ink);
    }
    for (int32_t offset = 28; offset <= 112; offset += 28) {
        plain_rect(s_reticle, cx - 8, cy + offset, 16, 2, ink);
    }

    /* Preliminary fixed markings; their exact appearance is subject to Q10. */
    lv_obj_t *triangle = make_label(s_reticle, "▲", app_assets_font_20(), 0xffd64a);
    lv_obj_align(triangle, LV_ALIGN_CENTER, 0, 1);
    lv_obj_t *three = make_label(s_reticle, "3", app_assets_font_14(), ink);
    lv_obj_set_pos(three, cx + 15, cy + 50);
    lv_obj_t *five = make_label(s_reticle, "5", app_assets_font_14(), ink);
    lv_obj_set_pos(five, cx + 15, cy + 106);
}

static void update_target(motion_frame_t frame)
{
    int32_t x = motion_target_x(frame, FIELD_W, TARGET_W);
    if (x != s_last_x) {
        lv_obj_set_x(s_target, x);
        s_last_x = x;
    }
}

static void render_frame(motion_frame_t frame)
{
    bool visible = frame.phase == MOTION_PHASE_MOVING || frame.phase == MOTION_PHASE_PAUSED;
    if (visible) {
        update_target(frame);
    }
    uint32_t exam_shots = s_flow.exam_score.shots;
    if (frame.phase == s_last_frame.phase && frame.pass == s_last_frame.pass &&
        frame.pause_used == s_last_frame.pause_used &&
        (s_flow.mode != MOTION_MODE_EXAM || exam_shots == s_last_exam_shots)) {
        return;
    }
    s_last_frame = frame;
    s_last_exam_shots = exam_shots;
    set_visible(s_target, visible);
    set_visible(s_reticle, visible || frame.phase == MOTION_PHASE_GAP);
    set_visible(s_message, false);

    switch (frame.phase) {
    case MOTION_PHASE_WAIT:
        lv_label_set_text(s_status, "准备开始 · 占位素材");
        lv_label_set_text(s_confirm_label, "O 开始");
        set_message("准备开始");
        break;
    case MOTION_PHASE_MOVING:
        if (s_flow.mode == MOTION_MODE_EXAM) {
            const motion_exam_result_t *exam = &s_flow.exam_score;
            lv_label_set_text_fmt(s_status,
                                  "第%u/5趟 · 移动中 · 已射 %lu",
                                  (unsigned)frame.pass, (unsigned long)exam->shots);
            lv_label_set_text_fmt(s_confirm_label, "O 确认 · 命中 %lu · 脱靶 %lu",
                                  (unsigned long)exam->hits, (unsigned long)exam->misses);
        } else {
            lv_label_set_text_fmt(s_status, "第%u/5趟 · 移动中", (unsigned)frame.pass);
            lv_label_set_text(s_confirm_label, frame.pause_used ? "本趟已暂停" : "O 暂停");
        }
        break;
    case MOTION_PHASE_PAUSED:
        lv_label_set_text_fmt(s_status, "第%u/5趟 · 已暂停", (unsigned)frame.pass);
        lv_label_set_text(s_confirm_label, "O 继续");
        break;
    case MOTION_PHASE_GAP:
        if (s_flow.mode == MOTION_MODE_EXAM) {
            const motion_exam_result_t *exam = &s_flow.exam_score;
            lv_label_set_text_fmt(s_status,
                                  "趟间空档 · 已射 %lu · 命中 %lu · 脱靶 %lu",
                                  (unsigned long)exam->shots,
                                  (unsigned long)exam->hits, (unsigned long)exam->misses);
            lv_label_set_text(s_confirm_label, "空档中 · 不计入");
        } else {
            lv_label_set_text_fmt(s_status, "第%u/5趟完成 · 趟间空档", (unsigned)frame.pass);
            lv_label_set_text(s_confirm_label, "空档中");
        }
        break;
    case MOTION_PHASE_FINISHED:
        stop_timer();
        lv_label_set_text(s_status, "本轮结束");
        lv_label_set_text(s_confirm_label, "重新开始");
        show_result();
        break;
    default:
        break;
    }
    lv_obj_center(s_confirm_label);
}

static void timer_cb(lv_timer_t *timer)
{
    if (timer == s_timer && s_root) {
        render_frame(motion_flow_frame(&s_flow, now_ms()));
    }
}

static void confirm_at(uint64_t pressed_ms)
{
    if (!s_root) {
        return;
    }
    uint64_t now = now_ms();
    motion_frame_t current = motion_flow_frame(&s_flow, now);
    motion_frame_t at_press = motion_flow_frame(&s_flow, pressed_ms);
    if (current.phase == MOTION_PHASE_FINISHED && s_last_frame.phase != MOTION_PHASE_FINISHED &&
        at_press.phase == MOTION_PHASE_FINISHED) {
        /* Finish must be shown before an input can restart the round. */
        render_frame(current);
        return;
    }
    /* The visible yellow triangle overlaps the silhouette's opaque pixels. */
    int32_t target_x = motion_target_x(at_press, FIELD_W, TARGET_W);
    bool hit = at_press.phase == MOTION_PHASE_MOVING &&
               target_hits_marker(target_x);
    motion_action_t action = motion_flow_confirm(&s_flow, pressed_ms, now, hit);
    if (action == MOTION_ACTION_STARTED) {
        stop_timer();
        s_timer = lv_timer_create(timer_cb, UPDATE_MS, NULL);
        if (!s_timer) {
            show_error("定时器创建失败，可返回");
            return;
        }
    } else if (action == MOTION_ACTION_RESTARTED) {
        stop_timer();
    }
    render_frame(motion_flow_frame(&s_flow, now));
    if (action == MOTION_ACTION_EXAM_CONFIRM && s_last_frame.phase == MOTION_PHASE_FINISHED) {
        /* A valid press immediately before the finish can arrive just after it. */
        show_result();
    }
}

void motion_view_confirm(void)
{
    confirm_at(now_ms());
}

static void confirm_event_cb(lv_event_t *event)
{
    (void)event;
    motion_view_confirm();
}

static void back_event_cb(lv_event_t *event)
{
    (void)event;
    if (s_return_cb) {
        s_return_cb();
    }
}

static lv_obj_t *make_button(int32_t x, int32_t y, int32_t width, int32_t height,
                             const char *text, lv_event_code_t event_code,
                             lv_event_cb_t event_cb, lv_obj_t **label_out)
{
    lv_obj_t *button = plain_rect(s_root, x, y, width, height, 0x232a31);
    lv_obj_set_style_radius(button, 6, 0);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(button, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(button, event_cb, event_code, NULL);
    lv_obj_t *label = make_label(button, text, app_assets_font_20(), 0xffffff);
    lv_obj_center(label);
    if (label_out) {
        *label_out = label;
    }
    return button;
}

void motion_view_open(lv_obj_t *parent, motion_mode_t mode, void (*return_cb)(void))
{
    motion_view_close();
    motion_flow_init(&s_flow, mode, now_ms());
    s_last_frame = (motion_frame_t) { .phase = MOTION_PHASE_INACTIVE };
    s_last_x = INT32_MIN;
    s_last_exam_shots = 0;
    s_return_cb = return_cb;

    s_root = plain_rect(parent, 0, 0, SCREEN_W, SCREEN_H, 0x05090a);
    lv_obj_t *field = plain_rect(s_root, 20, 60, FIELD_W, FIELD_H, 0x70817b);
    lv_obj_set_style_radius(field, 128, 0);
    lv_obj_set_style_clip_corner(field, true, 0);
    lv_obj_set_style_pad_all(field, 0, 0);

    s_target = lv_image_create(field);
    lv_obj_clear_flag(s_target, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_target, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(s_target, -TARGET_W, (FIELD_H - TARGET_H) / 2);
    lv_obj_set_size(s_target, TARGET_W, TARGET_H);
    make_reticle(field);

    s_message = make_label(field, "", app_assets_font_26(), 0x172223);
    lv_obj_set_style_text_align(s_message, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *title = make_label(s_root, mode == MOTION_MODE_TRAINING ? "训练模式" : "考试模式",
                                 app_assets_font_26(), 0xffffff);
    lv_obj_set_pos(title, 24, 12);
    s_status = make_label(s_root, "", app_assets_font_20(), 0xc8d1dc);
    lv_obj_set_pos(s_status, 198, 16);
    make_button(640, 8, 140, 44, "返回", LV_EVENT_SHORT_CLICKED, back_event_cb, NULL);
    int32_t confirm_width = mode == MOTION_MODE_EXAM ? 320 : 240;
    s_confirm_button = make_button((SCREEN_W - confirm_width) / 2, 426, confirm_width, 48,
                                   "O 开始", LV_EVENT_PRESSED,
                                   confirm_event_cb, &s_confirm_label);

    lv_image_header_t header;
    if (lv_image_decoder_get_info(APP_ASSET_MOTION_RUNNER, &header) != LV_RESULT_OK ||
        header.w == 0 || header.h == 0) {
        show_error("跑步素材读取失败，可返回");
        return;
    }
    lv_image_set_src(s_target, APP_ASSET_MOTION_RUNNER);
    lv_obj_set_size(s_target, TARGET_W, TARGET_H);
    lv_image_set_inner_align(s_target, LV_IMAGE_ALIGN_CONTAIN);
    if (!load_target_alpha()) {
        show_error("跑步素材透明轮廓读取失败，可返回");
        return;
    }
    remote_hid_set_motion_confirm_handler(confirm_at);
    render_frame(motion_flow_frame(&s_flow, now_ms()));
}

void motion_view_close(void)
{
    remote_hid_set_motion_confirm_handler(NULL);
    stop_timer();
    motion_flow_cancel(&s_flow);
    s_return_cb = NULL;
    if (s_root) {
        lv_obj_delete(s_root);
        s_root = NULL;
    }
    s_target = NULL;
    s_reticle = NULL;
    s_status = NULL;
    s_message = NULL;
    s_confirm_button = NULL;
    s_confirm_label = NULL;
}
