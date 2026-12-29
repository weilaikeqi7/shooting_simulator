#include "device_verify.h"

#include "app_features.h"

#if APP_ENABLE_DEVICE_VERIFY

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "hw_init.h"
#include "remote_hid.h"

#define DV_UART                         UART_NUM_0
#define DV_BAUD_RATE                    115200
#define DV_RAW_WIDTH                    HW_LCD_H_RES
#define DV_RAW_HEIGHT                   HW_LCD_V_RES
#define DV_BYTES_PER_PIXEL              2
#define DV_RAW_SIZE                     ((size_t)DV_RAW_WIDTH * DV_RAW_HEIGHT * DV_BYTES_PER_PIXEL)
#define DV_PIXEL_COUNT                  ((size_t)DV_RAW_WIDTH * DV_RAW_HEIGHT)
#define DV_REQUEST_PAYLOAD_MAX          64
#define DV_STREAM_CHUNK                 900
#define DV_TASK_STACK                   8192
#define DV_TASK_PRIORITY                2

#define DV_REQ_PING                     0x01
#define DV_REQ_KEY                      0x02
#define DV_REQ_TAP                      0x03
#define DV_REQ_SCREENSHOT               0x04
#define DV_REQ_INFO                     0x05
#define DV_REQ_HOLD                     0x06
#define DV_REQ_TRACE                    0x07

#define DV_RESP_ACK                     0x80
#define DV_RESP_SHOT_HEADER             0x81
#define DV_RESP_SHOT_DATA               0x82
#define DV_RESP_SHOT_END                0x83
#define DV_RESP_INFO                    0x84
#define DV_RESP_TRACE                   0x85
#define DV_RESP_ERROR                   0x7f

#define DV_STATUS_OK                    0
#define DV_STATUS_INVALID_ARGUMENT      1
#define DV_STATUS_NO_FRAME              2
#define DV_STATUS_UNAVAILABLE           3

#define DV_SHOT_FORMAT_RGB565LE         1
#define DV_SHOT_ENCODING_RLE16          1

#define DV_READY_MARKER                 "\r\n@DVREADY1\n"

static const char *TAG = "device_verify";
static uint8_t *s_capture;
static lv_display_t *s_disp;
static lv_indev_t *s_pointer;
static volatile int32_t s_touch_x;
static volatile int32_t s_touch_y;
static volatile int64_t s_touch_until_us;
static const void *volatile s_front_fb;
static volatile uint32_t s_front_seq;
static volatile int64_t s_refr_started_us;
static volatile int64_t s_render_started_us;
static volatile int64_t s_flush_started_us;
static volatile uint32_t s_last_render_ms;
static volatile uint32_t s_max_render_ms;
static volatile uint32_t s_last_flush_ms;
static volatile uint32_t s_last_refr_ms;

#define DV_TRACE_CAPACITY 64
typedef struct {
    uint32_t tick_ms;
    int16_t x;
    int16_t y;
    int16_t center_x;
    int16_t center_y;
} dv_trace_sample_t;

static dv_trace_sample_t s_motion_trace[DV_TRACE_CAPACITY];
static volatile uint32_t s_motion_trace_count;
static volatile bool s_motion_trace_active;
static int32_t s_trace_last_x = INT16_MIN;
static int32_t s_trace_last_y = INT16_MIN;

static void dv_trace_record_target(void)
{
    if (!__atomic_load_n(&s_motion_trace_active, __ATOMIC_ACQUIRE)) {
        return;
    }
    lv_obj_t *target = NULL;
    int32_t target_size = 0;
    lv_obj_t *screen = lv_screen_active();
    if (screen) {
        lv_obj_t *last = lv_obj_get_child(screen, -1);
        int32_t last_width = last ? lv_obj_get_width(last) : 0;
        if (last && (last_width == 300 || last_width == 78) &&
            lv_obj_get_height(last) == last_width) {
            target = last;
            target_size = last_width;
        }
    }
    if (!target) {
        return;
    }
    int32_t x = lv_obj_get_x(target);
    int32_t y = lv_obj_get_y(target);
    if (x == s_trace_last_x && y == s_trace_last_y) {
        return;
    }
    uint32_t pos = __atomic_load_n(&s_motion_trace_count, __ATOMIC_RELAXED);
    if (pos < DV_TRACE_CAPACITY) {
        s_motion_trace[pos].tick_ms = lv_tick_get();
        s_motion_trace[pos].x = (int16_t)x;
        s_motion_trace[pos].y = (int16_t)y;
        s_motion_trace[pos].center_x = (int16_t)(x + target_size / 2);
        s_motion_trace[pos].center_y = (int16_t)(y + target_size / 2);
        __atomic_store_n(&s_motion_trace_count, pos + 1U, __ATOMIC_RELEASE);
    }
    s_trace_last_x = x;
    s_trace_last_y = y;
}

void app_device_verify_on_frame(lv_display_t *disp, const void *fb)
{
    (void)disp;
    __atomic_store_n(&s_front_fb, fb, __ATOMIC_RELEASE);
    __atomic_add_fetch(&s_front_seq, 1U, __ATOMIC_ACQ_REL);
}

static void dv_display_event_cb(lv_event_t *event)
{
    int64_t now = esp_timer_get_time();
    switch (lv_event_get_code(event)) {
    case LV_EVENT_REFR_START:
        s_refr_started_us = now;
        s_max_render_ms = 0;
        break;
    case LV_EVENT_RENDER_START:
        s_render_started_us = now;
        break;
    case LV_EVENT_RENDER_READY: {
        uint32_t duration = (uint32_t)((now - s_render_started_us) / 1000);
        s_last_render_ms = duration;
        if (duration > s_max_render_ms) {
            s_max_render_ms = duration;
        }
        dv_trace_record_target();
        break;
    }
    case LV_EVENT_FLUSH_START:
        s_flush_started_us = now;
        break;
    case LV_EVENT_FLUSH_FINISH:
        s_last_flush_ms = (uint32_t)((now - s_flush_started_us) / 1000);
        break;
    case LV_EVENT_REFR_READY:
        s_last_refr_ms = (uint32_t)((now - s_refr_started_us) / 1000);
        break;
    default:
        break;
    }
}

static void test_pointer_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    int64_t until_us = __atomic_load_n(&s_touch_until_us, __ATOMIC_ACQUIRE);
    int32_t x = (int32_t)__atomic_load_n(&s_touch_x, __ATOMIC_RELAXED);
    int32_t y = (int32_t)__atomic_load_n(&s_touch_y, __ATOMIC_RELAXED);
    lv_display_t *disp = lv_indev_get_display(indev);
    if (disp &&
        lv_display_get_horizontal_resolution(disp) == DV_RAW_HEIGHT &&
        lv_display_get_vertical_resolution(disp) == DV_RAW_WIDTH) {
        int32_t physical_x = x;
        data->point.x = y;
        data->point.y = DV_RAW_WIDTH - 1 - physical_x;
    } else {
        data->point.x = x;
        data->point.y = y;
    }
    data->state = esp_timer_get_time() < until_us ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static uint32_t dv_crc32_init(void)
{
    return 0xffffffffU;
}

static uint32_t dv_crc32_update(uint32_t state, const void *data, size_t len)
{
    const uint8_t *bytes = (const uint8_t *)data;
    while (len-- > 0) {
        state ^= *bytes++;
        for (unsigned bit = 0; bit < 8; bit++) {
            state = (state >> 1) ^ (0xedb88320U & (0U - (state & 1U)));
        }
    }
    return state;
}

static uint32_t dv_crc32_final(uint32_t state)
{
    return state ^ 0xffffffffU;
}

static uint32_t dv_crc32(const void *data, size_t len)
{
    return dv_crc32_final(dv_crc32_update(dv_crc32_init(), data, len));
}

static void dv_put_u16(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)(value & 0xffU);
    dst[1] = (uint8_t)(value >> 8);
}

static void dv_put_u32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xffU);
    dst[1] = (uint8_t)((value >> 8) & 0xffU);
    dst[2] = (uint8_t)((value >> 16) & 0xffU);
    dst[3] = (uint8_t)((value >> 24) & 0xffU);
}

static uint16_t dv_get_u16(const uint8_t *src)
{
    return (uint16_t)(src[0] | ((uint16_t)src[1] << 8));
}

static uint32_t dv_get_u32(const uint8_t *src)
{
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

static void dv_write_all(const uint8_t *data, size_t len)
{
    while (len > 0) {
        int written = uart_write_bytes(DV_UART, data, len);
        if (written <= 0) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        data += written;
        len -= (size_t)written;
    }
}

static void dv_send_packet(uint8_t type, uint8_t seq, const uint8_t *payload, size_t len)
{
    if (len > DV_STREAM_CHUNK) {
        len = DV_STREAM_CHUNK;
    }

    uint8_t packet[2 + 4 + DV_STREAM_CHUNK + 4];
    packet[0] = 0xa5;
    packet[1] = 0x5a;
    packet[2] = type;
    packet[3] = seq;
    dv_put_u16(&packet[4], (uint16_t)len);
    if (len > 0 && payload) {
        memcpy(&packet[6], payload, len);
    }
    dv_put_u32(&packet[6 + len], dv_crc32(&packet[2], 4 + len));
    dv_write_all(packet, 6 + len + 4);
}

static void dv_send_ack(uint8_t seq, uint8_t request_type, uint8_t status)
{
    uint8_t payload[4] = { status, request_type, seq, 0 };
    dv_send_packet(DV_RESP_ACK, seq, payload, sizeof(payload));
}

static void dv_send_error(uint8_t seq, const char *message)
{
    dv_send_packet(DV_RESP_ERROR, seq, (const uint8_t *)message, strlen(message));
}

typedef void (*dv_emit_fn_t)(void *ctx, const uint8_t *data, size_t len);

typedef struct {
    const uint16_t *pixels;
    dv_emit_fn_t emit;
    void *ctx;
} dv_rle_walk_t;

static void dv_rle_emit_u16(dv_rle_walk_t *walk, uint16_t value)
{
    uint8_t bytes[2];
    dv_put_u16(bytes, value);
    walk->emit(walk->ctx, bytes, sizeof(bytes));
}

static void dv_rle_emit_literals(dv_rle_walk_t *walk, size_t start, size_t end)
{
    while (start < end) {
        size_t count = end - start;
        if (count > 0x7fffU) {
            count = 0x7fffU;
        }
        dv_rle_emit_u16(walk, (uint16_t)(0x8000U | count));
        walk->emit(walk->ctx, (const uint8_t *)&walk->pixels[start], count * sizeof(uint16_t));
        start += count;
    }
}

static void dv_rle_walk_pixels(const uint16_t *pixels, size_t pixel_count,
                               dv_emit_fn_t emit, void *ctx)
{
    dv_rle_walk_t walk = { .pixels = pixels, .emit = emit, .ctx = ctx };
    size_t literal_start = 0;
    size_t index = 0;

    while (index < pixel_count) {
        size_t run = 1;
        while (run < 0x7fffU && index + run < pixel_count &&
               pixels[index + run] == pixels[index]) {
            run++;
        }

        if (run >= 3) {
            dv_rle_emit_literals(&walk, literal_start, index);
            dv_rle_emit_u16(&walk, (uint16_t)run);
            dv_rle_emit_u16(&walk, pixels[index]);
            index += run;
            literal_start = index;
        } else {
            index += run;
        }
    }
    dv_rle_emit_literals(&walk, literal_start, pixel_count);
}

typedef struct {
    uint32_t crc;
    size_t size;
} dv_count_ctx_t;

static void dv_count_emit(void *ctx, const uint8_t *data, size_t len)
{
    dv_count_ctx_t *count = (dv_count_ctx_t *)ctx;
    count->crc = dv_crc32_update(count->crc, data, len);
    count->size += len;
}

typedef struct {
    uint8_t seq;
    uint8_t buffer[DV_STREAM_CHUNK];
    size_t used;
} dv_stream_ctx_t;

static void dv_stream_flush(dv_stream_ctx_t *stream)
{
    if (stream->used > 0) {
        dv_send_packet(DV_RESP_SHOT_DATA, stream->seq, stream->buffer, stream->used);
        stream->used = 0;
    }
}

static void dv_stream_emit(void *ctx, const uint8_t *data, size_t len)
{
    dv_stream_ctx_t *stream = (dv_stream_ctx_t *)ctx;
    while (len > 0) {
        size_t room = sizeof(stream->buffer) - stream->used;
        size_t copy = len < room ? len : room;
        memcpy(&stream->buffer[stream->used], data, copy);
        stream->used += copy;
        data += copy;
        len -= copy;
        if (stream->used == sizeof(stream->buffer)) {
            dv_stream_flush(stream);
        }
    }
}

static void dv_send_screenshot(uint8_t seq)
{
    if (!s_capture) {
        dv_send_error(seq, "capture buffer unavailable");
        return;
    }
    if (esp_lv_adapter_lock(1000) != ESP_OK) {
        dv_send_error(seq, "lvgl lock timeout");
        return;
    }

    const void *front = __atomic_load_n(&s_front_fb, __ATOMIC_ACQUIRE);
    uint32_t frame_seq = __atomic_load_n(&s_front_seq, __ATOMIC_ACQUIRE);
    if (front) {
        memcpy(s_capture, front, DV_RAW_SIZE);
    }
    esp_lv_adapter_unlock();

    if (!front) {
        dv_send_error(seq, "no presented frame");
        return;
    }

    uint32_t raw_crc = dv_crc32(s_capture, DV_RAW_SIZE);
    dv_count_ctx_t count = { .crc = dv_crc32_init(), .size = 0 };
    const uint16_t *pixels = (const uint16_t *)s_capture;
    dv_rle_walk_pixels(pixels, DV_PIXEL_COUNT, dv_count_emit, &count);
    uint32_t data_crc = dv_crc32_final(count.crc);

    uint8_t header[28] = { 0 };
    dv_put_u16(&header[0], DV_RAW_WIDTH);
    dv_put_u16(&header[2], DV_RAW_HEIGHT);
    header[4] = DV_SHOT_FORMAT_RGB565LE;
    header[5] = DV_SHOT_ENCODING_RLE16;
    dv_put_u32(&header[8], frame_seq);
    dv_put_u32(&header[12], (uint32_t)DV_RAW_SIZE);
    dv_put_u32(&header[16], (uint32_t)count.size);
    dv_put_u32(&header[20], raw_crc);
    dv_put_u32(&header[24], data_crc);
    dv_send_packet(DV_RESP_SHOT_HEADER, seq, header, sizeof(header));

    dv_stream_ctx_t stream = { .seq = seq, .used = 0 };
    dv_rle_walk_pixels(pixels, DV_PIXEL_COUNT, dv_stream_emit, &stream);
    dv_stream_flush(&stream);

    uint8_t end_payload[12];
    dv_put_u32(&end_payload[0], frame_seq);
    dv_put_u32(&end_payload[4], raw_crc);
    dv_put_u32(&end_payload[8], data_crc);
    dv_send_packet(DV_RESP_SHOT_END, seq, end_payload, sizeof(end_payload));
}

static void dv_send_info(uint8_t seq)
{
    multi_heap_info_t internal = { 0 };
    multi_heap_info_t psram = { 0 };
    heap_caps_get_info(&internal, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&psram, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    uint32_t fps = 0;
    (void)esp_lv_adapter_get_fps(s_disp, &fps);
    uint32_t tick = 0;
    if (esp_lv_adapter_lock(100) == ESP_OK) {
        tick = lv_tick_get();
        esp_lv_adapter_unlock();
    }

    char json[384];
    int written = snprintf(json, sizeof(json),
                           "{\"fw\":\"P9DV1\",\"width\":%d,\"height\":%d,"
                           "\"frame_seq\":%" PRIu32 ",\"fps\":%" PRIu32 ","
                           "\"tick_ms\":%" PRIu32 ",\"internal_free\":%u,"
                           "\"internal_largest\":%u,\"internal_min_free\":%u,"
                           "\"psram_free\":%u,\"psram_largest\":%u,"
                           "\"psram_min_free\":%u,\"render_ms\":%" PRIu32 ","
                           "\"max_render_ms\":%" PRIu32 ",\"flush_ms\":%" PRIu32 ","
                           "\"refr_ms\":%" PRIu32 "}",
                           DV_RAW_WIDTH, DV_RAW_HEIGHT,
                           __atomic_load_n(&s_front_seq, __ATOMIC_ACQUIRE), fps, tick,
                           (unsigned)internal.total_free_bytes,
                           (unsigned)internal.largest_free_block,
                           (unsigned)internal.minimum_free_bytes,
                           (unsigned)psram.total_free_bytes,
                           (unsigned)psram.largest_free_block,
                           (unsigned)psram.minimum_free_bytes,
                           s_last_render_ms, s_max_render_ms,
                           s_last_flush_ms, s_last_refr_ms);
    if (written <= 0 || written >= (int)sizeof(json)) {
        dv_send_error(seq, "info formatting failed");
        return;
    }
    dv_send_packet(DV_RESP_INFO, seq, (const uint8_t *)json, (size_t)written);
}

static bool dv_key_allowed(uint32_t key)
{
    switch (key) {
    case REMOTE_KEY_LOOKBON_JOY_UP:
    case REMOTE_KEY_LOOKBON_JOY_DOWN:
    case REMOTE_KEY_LOOKBON_JOY_LEFT:
    case REMOTE_KEY_LOOKBON_JOY_RIGHT:
    case REMOTE_KEY_LOOKBON_BTN_O:
    case REMOTE_KEY_LOOKBON_BTN_A:
    case REMOTE_KEY_LOOKBON_BTN_B:
    case REMOTE_KEY_LOOKBON_BTN_C:
    case REMOTE_KEY_LOOKBON_BTN_D:
    case REMOTE_KEY_LOOKBON_BTN_BACK:
        return true;
    default:
        return false;
    }
}

static bool dv_joystick_allowed(uint32_t key)
{
    return key == 0 ||
           key == REMOTE_KEY_LOOKBON_JOY_UP ||
           key == REMOTE_KEY_LOOKBON_JOY_DOWN ||
           key == REMOTE_KEY_LOOKBON_JOY_LEFT ||
           key == REMOTE_KEY_LOOKBON_JOY_RIGHT;
}

static void dv_send_motion_trace(uint8_t seq)
{
    uint32_t count = __atomic_load_n(&s_motion_trace_count, __ATOMIC_ACQUIRE);
    if (count > DV_TRACE_CAPACITY) {
        count = DV_TRACE_CAPACITY;
    }
    uint8_t response[2 + DV_TRACE_CAPACITY * sizeof(dv_trace_sample_t)];
    response[0] = (uint8_t)(count & 0xffU);
    response[1] = (uint8_t)(count >> 8);
    memcpy(&response[2], s_motion_trace, count * sizeof(dv_trace_sample_t));
    dv_send_packet(DV_RESP_TRACE, seq, response, 2 + count * sizeof(dv_trace_sample_t));
}

static void dv_process_request(uint8_t type, uint8_t seq, const uint8_t *payload, size_t len)
{
    switch (type) {
    case DV_REQ_PING:
        if (len != 0) {
            dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
        } else {
            dv_send_ack(seq, type, DV_STATUS_OK);
        }
        break;

    case DV_REQ_KEY:
        if (len != 5) {
            dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
            break;
        }
        {
            uint32_t key = dv_get_u32(payload);
            if (payload[4] > 1 || !dv_key_allowed(key)) {
                dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
                break;
            }
            esp_err_t ret = remote_hid_test_inject_key(key, payload[4] != 0);
            dv_send_ack(seq, type, ret == ESP_OK ? DV_STATUS_OK : DV_STATUS_UNAVAILABLE);
        }
        break;

    case DV_REQ_TAP:
        if (len != 6) {
            dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
            break;
        }
        {
            int16_t x = (int16_t)dv_get_u16(&payload[0]);
            int16_t y = (int16_t)dv_get_u16(&payload[2]);
            uint16_t duration_ms = dv_get_u16(&payload[4]);
            if (x < 0 || x >= DV_RAW_WIDTH || y < 0 || y >= DV_RAW_HEIGHT ||
                duration_ms < 20 || duration_ms > 2000) {
                dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
                break;
            }
            __atomic_store_n(&s_touch_x, x, __ATOMIC_RELAXED);
            __atomic_store_n(&s_touch_y, y, __ATOMIC_RELAXED);
            __atomic_store_n(&s_touch_until_us,
                             esp_timer_get_time() + (int64_t)duration_ms * 1000,
                             __ATOMIC_RELEASE);
            dv_send_ack(seq, type, DV_STATUS_OK);
        }
        break;

    case DV_REQ_SCREENSHOT:
        if (len != 0) {
            dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
        } else {
            dv_send_screenshot(seq);
        }
        break;

    case DV_REQ_INFO:
        if (len != 0) {
            dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
        } else {
            dv_send_info(seq);
        }
        break;

    case DV_REQ_HOLD:
        if (len != 6) {
            dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
            break;
        }
        {
            uint32_t key = dv_get_u32(payload);
            uint16_t duration_ms = dv_get_u16(&payload[4]);
            if (!dv_joystick_allowed(key) || key == 0 ||
                duration_ms < 30 || duration_ms > 2000) {
                dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
                break;
            }
            __atomic_store_n(&s_motion_trace_count, 0U, __ATOMIC_RELAXED);
            s_trace_last_x = INT16_MIN;
            s_trace_last_y = INT16_MIN;
            __atomic_store_n(&s_motion_trace_active, true, __ATOMIC_RELEASE);
            remote_hid_test_set_joystick(key);
            dv_send_ack(seq, type, DV_STATUS_OK);
            vTaskDelay(pdMS_TO_TICKS(duration_ms));
            remote_hid_test_set_joystick(0);
            vTaskDelay(pdMS_TO_TICKS(180));
            __atomic_store_n(&s_motion_trace_active, false, __ATOMIC_RELEASE);
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        break;

    case DV_REQ_TRACE:
        if (len != 0) {
            dv_send_ack(seq, type, DV_STATUS_INVALID_ARGUMENT);
        } else {
            dv_send_motion_trace(seq);
        }
        break;

    default:
        dv_send_error(seq, "unknown request");
        break;
    }
}

static void device_verify_task(void *arg)
{
    (void)arg;
    uint8_t header[4];
    uint8_t payload[DV_REQUEST_PAYLOAD_MAX];
    uint8_t crc_bytes[4];
    size_t header_pos = 0;
    size_t payload_pos = 0;
    size_t crc_pos = 0;
    uint8_t stage = 0;
    uint16_t payload_len = 0;
    bool session_started = false;
    int64_t next_ready_us = esp_timer_get_time() + 1000000;

    while (true) {
        if (!session_started && esp_timer_get_time() >= next_ready_us) {
            dv_write_all((const uint8_t *)DV_READY_MARKER, sizeof(DV_READY_MARKER) - 1);
            next_ready_us = esp_timer_get_time() + 1000000;
        }
        uint8_t byte = 0;
        if (uart_read_bytes(DV_UART, &byte, 1, pdMS_TO_TICKS(100)) != 1) {
            continue;
        }

        if (stage == 0) {
            if (byte == 0x5a) {
                stage = 1;
            }
            continue;
        }
        if (stage == 1) {
            if (byte == 0xa5) {
                stage = 2;
                header_pos = 0;
            } else if (byte != 0x5a) {
                stage = 0;
            }
            continue;
        }
        if (stage == 2) {
            header[header_pos++] = byte;
            if (header_pos == sizeof(header)) {
                payload_len = dv_get_u16(&header[2]);
                if (payload_len > DV_REQUEST_PAYLOAD_MAX) {
                    stage = 0;
                    continue;
                }
                payload_pos = 0;
                crc_pos = 0;
                stage = payload_len == 0 ? 4 : 3;
            }
            continue;
        }
        if (stage == 3) {
            payload[payload_pos++] = byte;
            if (payload_pos == payload_len) {
                stage = 4;
            }
            continue;
        }

        crc_bytes[crc_pos++] = byte;
        if (crc_pos == sizeof(crc_bytes)) {
            uint8_t crc_input[4 + DV_REQUEST_PAYLOAD_MAX];
            memcpy(crc_input, header, sizeof(header));
            memcpy(&crc_input[4], payload, payload_len);
            uint32_t expected = dv_get_u32(crc_bytes);
            uint32_t actual = dv_crc32(crc_input, 4 + payload_len);
            if (expected == actual) {
                session_started = true;
                dv_process_request(header[0], header[1], payload, payload_len);
            }
            stage = 0;
        }
    }
}

esp_err_t device_verify_start(lv_display_t *disp)
{
    s_disp = disp;
    s_capture = (uint8_t *)heap_caps_malloc(DV_RAW_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_capture) {
        s_capture = (uint8_t *)heap_caps_malloc(DV_RAW_SIZE, MALLOC_CAP_8BIT);
    }
    if (!s_capture) {
        return ESP_ERR_NO_MEM;
    }
    memset(s_capture, 0, DV_RAW_SIZE);

    if (esp_lv_adapter_lock(-1) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    s_pointer = lv_indev_create();
    if (s_pointer) {
        lv_indev_set_type(s_pointer, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(s_pointer, test_pointer_read_cb);
        lv_indev_set_display(s_pointer, disp);
    }
    lv_display_add_event_cb(disp, dv_display_event_cb, LV_EVENT_ALL, NULL);
    esp_lv_adapter_unlock();
    if (!s_pointer) {
        return ESP_ERR_NO_MEM;
    }

    uart_config_t uart_config = {
        .baud_rate = DV_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t ret = uart_param_config(DV_UART, &uart_config);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = uart_driver_install(DV_UART, 4096, 16384, 0, NULL, 0);
    if (ret != ESP_OK) {
        return ret;
    }
    uart_flush_input(DV_UART);

    esp_log_level_set("*", ESP_LOG_NONE);
    vTaskDelay(pdMS_TO_TICKS(150));
    dv_write_all((const uint8_t *)DV_READY_MARKER, sizeof(DV_READY_MARKER) - 1);

    BaseType_t created = xTaskCreateWithCaps(device_verify_task, "device_verify",
                                             DV_TASK_STACK, NULL, DV_TASK_PRIORITY, NULL,
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (created != pdPASS) {
        created = xTaskCreate(device_verify_task, "device_verify",
                              DV_TASK_STACK, NULL, DV_TASK_PRIORITY, NULL);
    }
    if (created != pdPASS) {
        ESP_LOGE(TAG, "Failed to create device verify task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

#endif
