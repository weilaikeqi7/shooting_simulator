#include "pc_sim.h"
#include "shooting_app.h"
#include "assets_init.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "src/libs/lodepng/lodepng.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static uint32_t frame[PC_W * PC_H];
static uint32_t draw_buffer[PC_W * PC_H];
static uint64_t flush_count;
static lv_display_t *display;
static int display_rotation;
static lv_indev_t *keypad, *pointer;
static lv_group_t *group;
static void (*motion_handler)(uint64_t);
static uint64_t virtual_ms;
static LARGE_INTEGER real_origin, real_freq;
static bool virtual_clock = true;
static uint32_t prng = 12345;
static uint32_t key_value;
static bool key_pressed, key_edge;
static lv_point_t mouse_point;
static bool mouse_pressed;
static HWND window;
static bool running = true;
static wchar_t output_dir[1024];

#define PC_REMOTE_KEY_HOLD_DELAY_MS 15
#define PC_REMOTE_KEY_REPEAT_MS    30

uint64_t pc_now(void)
{
    if (virtual_clock) return virtual_ms;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (uint64_t)((now.QuadPart - real_origin.QuadPart) * 1000 / real_freq.QuadPart);
}
static uint32_t tick_cb(void) { return (uint32_t)pc_now(); }
int64_t esp_timer_get_time(void) { return (int64_t)pc_now() * 1000; }
void pc_seed(uint32_t seed) { prng = seed ? seed : 1; }
uint32_t esp_random(void)
{
    prng ^= prng << 13; prng ^= prng >> 17; prng ^= prng << 5;
    return prng;
}
void remote_hid_set_motion_confirm_handler(void (*handler)(uint64_t)) { motion_handler = handler; }
esp_err_t remote_hid_start(lv_display_t *disp) { (void)disp; return ESP_OK; }

static void key_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->key = key_value;
    if (motion_handler && key_value == REMOTE_KEY_LOOKBON_BTN_O) {
        if (key_pressed && key_edge) {
            key_edge = false;
            motion_handler(pc_now());
        }
        data->state = LV_INDEV_STATE_RELEASED;
    } else {
        data->state = key_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        key_edge = false;
    }
}
static void pointer_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    int x = mouse_point.x;
    int y = mouse_point.y;
    switch (display_rotation) {
        case 90:
            data->point.x = y;
            data->point.y = PC_W - 1 - x;
            break;
        case 180:
            data->point.x = PC_W - 1 - x;
            data->point.y = PC_H - 1 - y;
            break;
        case 270:
            data->point.x = PC_H - 1 - y;
            data->point.y = x;
            break;
        default:
            data->point.x = x;
            data->point.y = y;
            break;
    }
    data->state = mouse_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    flush_count++;
    const int logical_w = pc_logical_width();
    const int logical_h = pc_logical_height();
    const uint32_t *source = (const uint32_t *)px;
    const unsigned area_w = (unsigned)(area->x2 - area->x1 + 1);
    for (int y = area->y1; y <= area->y2; y++) {
        for (int x = area->x1; x <= area->x2; x++) {
            uint32_t pixel = source[(unsigned)(y - area->y1) * area_w +
                                    (unsigned)(x - area->x1)];
            int physical_x;
            int physical_y;
            switch (display_rotation) {
                case 90:
                    physical_x = PC_W - 1 - y;
                    physical_y = x;
                    break;
                case 180:
                    physical_x = PC_W - 1 - x;
                    physical_y = PC_H - 1 - y;
                    break;
                case 270:
                    physical_x = y;
                    physical_y = PC_H - 1 - x;
                    break;
                default:
                    physical_x = x;
                    physical_y = y;
                    break;
            }
            if ((unsigned)physical_x < PC_W && (unsigned)physical_y < PC_H) {
                frame[physical_y * PC_W + physical_x] = pixel;
            }
        }
    }
    (void)logical_w;
    (void)logical_h;
    lv_display_flush_ready(disp);
    if (window) InvalidateRect(window, NULL, FALSE);
}
uint64_t pc_flush_count(void) { return flush_count; }
static void dispatch_messages(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) { running = false; break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}
void pc_refresh(void)
{
    lv_timer_handler();
    lv_obj_update_layout(lv_scr_act());
    lv_refr_now(display);
    if (window) UpdateWindow(window);
}
void pc_advance(uint64_t ms)
{
    if (virtual_clock) {
        virtual_ms += ms;
        pc_refresh();
        dispatch_messages();
    } else {
        uint64_t end = pc_now() + ms;
        while (running && pc_now() < end) {
            dispatch_messages();
            lv_timer_handler();
            Sleep(5);
        }
        pc_refresh();
    }
}
void pc_advance_polled(uint64_t ms)
{
    while(ms > 0) {
        uint64_t step = ms > 15 ? 15 : ms;
        pc_advance(step);
        lv_indev_read(keypad);
        pc_refresh();
        ms -= step;
    }
}
void pc_key_down(uint32_t key)
{
    if (key_pressed && key == key_value) return;
    key_value = key; key_pressed = true; key_edge = true;
    lv_indev_read(keypad);
    pc_refresh();
}
void pc_key_up(void)
{
    key_pressed = false; key_edge = false;
    lv_indev_read(keypad);
    pc_refresh();
}
void pc_key(uint32_t key) { pc_key_down(key); pc_key_up(); }
void pc_pointer(int x, int y, bool down)
{
    mouse_point.x = x; mouse_point.y = y; mouse_pressed = down;
    lv_indev_read(pointer);
    pc_refresh();
}
void pc_click(int x, int y) { pc_pointer(x, y, true); pc_pointer(x, y, false); }
static void logical_to_physical(int x, int y, int *physical_x, int *physical_y)
{
    switch (display_rotation) {
        case 90:
            *physical_x = PC_W - 1 - y;
            *physical_y = x;
            break;
        case 180:
            *physical_x = PC_W - 1 - x;
            *physical_y = PC_H - 1 - y;
            break;
        case 270:
            *physical_x = y;
            *physical_y = PC_H - 1 - x;
            break;
        default:
            *physical_x = x;
            *physical_y = y;
            break;
    }
}
void pc_click_logical(int x, int y)
{
    int physical_x;
    int physical_y;
    logical_to_physical(x, y, &physical_x, &physical_y);
    pc_click(physical_x, physical_y);
}
int pc_display_rotation(void) { return display_rotation; }
int pc_logical_width(void) { return (display_rotation == 90 || display_rotation == 270) ? PC_H : PC_W; }
int pc_logical_height(void) { return (display_rotation == 90 || display_rotation == 270) ? PC_W : PC_H; }
void pc_set_display_rotation(int rotation)
{
    rotation %= 360;
    if (rotation < 0) rotation += 360;
    if (rotation != 0 && rotation != 90 && rotation != 180 && rotation != 270) return;
    if (display_rotation == rotation) return;
    display_rotation = rotation;
    memset(frame, 0, sizeof(frame));
    if (display) {
        lv_display_set_resolution(display, pc_logical_width(), pc_logical_height());
        lv_display_set_buffers(display, draw_buffer, NULL, sizeof(draw_buffer),
                               LV_DISPLAY_RENDER_MODE_FULL);
        lv_obj_t *screen = lv_display_get_screen_active(display);
        if (screen) lv_obj_invalidate(screen);
    }
}
uint32_t pc_pixel(int x, int y) { return frame[y * PC_W + x] & 0xffffff; }
uint64_t pc_frame_hash(void)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned i = 0; i < PC_W * PC_H; i++) {
        hash ^= frame[i] & 0xffffff;
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}
static unsigned count_objects(lv_obj_t *obj)
{
    unsigned count = 1;
    for (unsigned i = 0; i < lv_obj_get_child_count(obj); i++)
        count += count_objects(lv_obj_get_child(obj, i));
    return count;
}
unsigned pc_object_count(void) { return count_objects(lv_scr_act()); }
unsigned pc_timer_count(void)
{
    unsigned count = 0;
    for (lv_timer_t *t = lv_timer_get_next(NULL); t; t = lv_timer_get_next(t)) count++;
    return count;
}
static bool wide_from_arg(const char *arg, wchar_t *dst, int capacity)
{
    return MultiByteToWideChar(CP_ACP, 0, arg, -1, dst, capacity) > 0;
}
static bool path_join(wchar_t *out, size_t capacity, const wchar_t *base, const wchar_t *name)
{
    if (wcslen(base) + wcslen(name) + 2 > capacity) return false;
    wcscpy(out, base); wcscat(out, L"\\"); wcscat(out, name); return true;
}
bool pc_screenshot(const char *name)
{
    pc_refresh();
    uint8_t *rgba = malloc(sizeof(frame));
    if (!rgba) return false;
    for (unsigned i = 0; i < PC_W * PC_H; i++) {
        uint32_t p = frame[i];
        rgba[i*4] = (uint8_t)(p >> 16); rgba[i*4+1] = (uint8_t)(p >> 8);
        rgba[i*4+2] = (uint8_t)p; rgba[i*4+3] = 255;
    }
    uint8_t *png = NULL; size_t png_size = 0;
    unsigned error = lodepng_encode32(&png, &png_size, rgba, PC_W, PC_H);
    free(rgba);
    wchar_t filename[128], path[1200];
    bool ok = !error && wide_from_arg(name, filename, 128) &&
              path_join(path, 1200, output_dir, filename);
    if (ok) {
        FILE *f = _wfopen(path, L"wb");
        if (f) { ok = fwrite(png, 1, png_size, f) == png_size; fclose(f); }
        else ok = false;
    }
    if (png) lv_free(png);
    if (ok) printf("SCREENSHOT %s\n", name);
    return ok;
}
static uint32_t map_key(WPARAM vk)
{
    switch (vk) {
        case VK_UP: return REMOTE_KEY_LOOKBON_JOY_UP;
        case VK_DOWN: return REMOTE_KEY_LOOKBON_JOY_DOWN;
        case VK_LEFT: return REMOTE_KEY_LOOKBON_JOY_LEFT;
        case VK_RIGHT: return REMOTE_KEY_LOOKBON_JOY_RIGHT;
        case VK_RETURN: case 'O': return REMOTE_KEY_LOOKBON_BTN_O;
        case 'A': return REMOTE_KEY_LOOKBON_BTN_A;
        case 'B': return REMOTE_KEY_LOOKBON_BTN_B;
        case 'C': return REMOTE_KEY_LOOKBON_BTN_C;
        case 'D': return REMOTE_KEY_LOOKBON_BTN_D;
        case VK_ESCAPE: return REMOTE_KEY_LOOKBON_BTN_BACK;
        default: return 0;
    }
}
static void paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rect; GetClientRect(hwnd, &rect);
    BITMAPINFO bmi = { 0 };
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = PC_W; bmi.bmiHeader.biHeight = -PC_H;
    bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    StretchDIBits(hdc, 0, 0, rect.right, rect.bottom, 0, 0, PC_W, PC_H,
                  frame, &bmi, DIB_RGB_COLORS, SRCCOPY);
    EndPaint(hwnd, &ps);
}
static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) { paint(hwnd); return 0; }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_DESTROY) { running = false; PostQuitMessage(0); return 0; }
    if (msg == WM_KEYDOWN && keypad) {
        if (wp == VK_F12 && !(lp & (1L << 30))) {
            char name[64]; snprintf(name,sizeof(name),"manual-%llu.png",(unsigned long long)pc_now());
            pc_screenshot(name);
        } else {
            uint32_t key = map_key(wp);
            if (key && !(lp & (1L << 30))) pc_key_down(key);
        }
        return 0;
    }
    if (msg == WM_KEYUP && keypad) { if (map_key(wp)) pc_key_up(); return 0; }
    if ((msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEMOVE) && pointer) {
        if (msg == WM_MOUSEMOVE && !mouse_pressed) return 0;
        RECT rect; GetClientRect(hwnd, &rect);
        if (rect.right > 0 && rect.bottom > 0) {
            int x = (int)(short)LOWORD(lp) * PC_W / rect.right;
            int y = (int)(short)HIWORD(lp) * PC_H / rect.bottom;
            if (x < 0) x = 0; if (x >= PC_W) x = PC_W - 1;
            if (y < 0) y = 0; if (y >= PC_H) y = PC_H - 1;
            if (msg == WM_LBUTTONDOWN) SetCapture(hwnd);
            pc_pointer(x, y, msg != WM_LBUTTONUP);
            if (msg == WM_LBUTTONUP) ReleaseCapture();
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static bool open_window(void)
{
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndproc; wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"ShootingSimulatorPCWindow";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    RECT r = {0,0,PC_W,PC_H};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    window = CreateWindowExW(0, wc.lpszClassName, L"Shooting Simulator - Windows",
                             WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right-r.left, r.bottom-r.top, NULL, NULL, wc.hInstance, NULL);
    if (!window) return false;
    ShowWindow(window, SW_SHOW); UpdateWindow(window);
    return true;
}
bool pc_window_visible(void)
{
    RECT r;
    return window && IsWindowVisible(window) && GetClientRect(window,&r) &&
           r.right == PC_W && r.bottom == PC_H;
}
bool pc_window_key(int vk)
{
    if (!window) return false;
    SendMessageW(window, WM_KEYDOWN, vk, 0);
    SendMessageW(window, WM_KEYUP, vk, 0);
    return true;
}
bool pc_window_resize(int width, int height)
{
    if (!window) return false;
    RECT r = {0, 0, width, height};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    if (!SetWindowPos(window, NULL, 0, 0, r.right - r.left, r.bottom - r.top,
                      SWP_NOMOVE | SWP_NOZORDER)) return false;
    dispatch_messages(); GetClientRect(window, &r);
    return r.right == width && r.bottom == height;
}
bool pc_window_click(int x, int y)
{
    if (!window) return false;
    LPARAM p = MAKELPARAM(x, y);
    SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, p);
    SendMessageW(window, WM_LBUTTONUP, 0, p);
    return true;
}
static bool init_lvgl(void)
{
    lv_init();
    lv_tick_set_cb(tick_cb);
    display = lv_display_create(PC_W, PC_H);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display, draw_buffer, NULL, sizeof(draw_buffer), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display, flush_cb);
    group = lv_group_create(); lv_group_set_default(group);
    keypad = lv_indev_create(); lv_indev_set_type(keypad, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(keypad, key_read); lv_indev_set_display(keypad, display);
    lv_indev_set_group(keypad, group); lv_indev_set_mode(keypad, LV_INDEV_MODE_EVENT);
    lv_indev_set_long_press_time(keypad, PC_REMOTE_KEY_HOLD_DELAY_MS);
    lv_indev_set_long_press_repeat_time(keypad, PC_REMOTE_KEY_REPEAT_MS);
    pointer = lv_indev_create(); lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, pointer_read); lv_indev_set_display(pointer, display);
    lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
    if (app_assets_init() != ESP_OK) { fprintf(stderr, "MiSans or FreeType initialization failed\n"); return false; }
    shooting_app_start(display);
    pc_refresh();
    return true;
}
int main(int argc, char **argv)
{
    const char *test = NULL, *out = NULL, *assets = NULL;
    bool visible = false, real = false;
    for (int i=1;i<argc;i++) {
        if (!strcmp(argv[i],"--test") && i+1<argc) test=argv[++i];
        else if (!strcmp(argv[i],"--out") && i+1<argc) out=argv[++i];
        else if (!strcmp(argv[i],"--assets") && i+1<argc) assets=argv[++i];
        else if (!strcmp(argv[i],"--visible")) visible=true;
        else if (!strcmp(argv[i],"--real")) real=true;
        else { fprintf(stderr,"Unknown argument: %s\n",argv[i]); return 2; }
    }
    wchar_t root[1024], asset_dir[1024], temp[1024];
    GetModuleFileNameW(NULL, root, 1024);
    for (int i=0;i<3;i++) { wchar_t *p=wcsrchr(root,L'\\'); if (!p) return 2; *p=0; }
    if (out) { if (!wide_from_arg(out,output_dir,1024)) return 2; }
    else {
        path_join(temp,1024,root,L"pc_sim\\out"); CreateDirectoryW(temp,NULL);
        path_join(output_dir,1024,temp,L"manual"); CreateDirectoryW(output_dir,NULL);
    }
    if (assets) { if (!wide_from_arg(assets,asset_dir,1024)) return 2; }
    else path_join(asset_dir,1024,root,L"main\\assets");
    if (!SetCurrentDirectoryW(asset_dir)) { fprintf(stderr,"Asset directory unavailable\n"); return 2; }
    virtual_clock = test && !real;
    QueryPerformanceFrequency(&real_freq); QueryPerformanceCounter(&real_origin);
    typedef BOOL (WINAPI *dpi_aware_fn)(void);
    dpi_aware_fn dpi_aware = (dpi_aware_fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDPIAware");
    if (dpi_aware) dpi_aware();
    if (!init_lvgl()) return 3;
    if (!test || visible) {
        if (!open_window()) { fprintf(stderr,"CreateWindow failed: %lu\n",(unsigned long)GetLastError()); return 4; }
        pc_refresh(); dispatch_messages();
    }
    if (test) {
        int result = pc_run_test(test);
        if (window) DestroyWindow(window);
        return result;
    }
    while (running) {
        dispatch_messages(); lv_timer_handler(); Sleep(5);
    }
    return 0;
}
