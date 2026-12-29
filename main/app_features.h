/**
 * @brief 应用功能开关（可在编译前修改，或通过 CMake -DAPP_ENABLE_COLOR_TEST=1 传入）
 *
 * APP_ENABLE_COLOR_TEST：GPIO0 切换 + 纯色/色条测试页。默认关闭，仅运行 lv_demo_widgets。
 */
#pragma once

#ifndef APP_ENABLE_COLOR_TEST
#define APP_ENABLE_COLOR_TEST 0
#endif

/**
 * APP_ENABLE_DEVICE_VERIFY：仅测试固件启用的串口截图、按键与指针注入通道。
 * 默认关闭，不改变发布固件的界面和输入路径。
 */
#ifndef APP_ENABLE_DEVICE_VERIFY
#define APP_ENABLE_DEVICE_VERIFY 0
#endif
