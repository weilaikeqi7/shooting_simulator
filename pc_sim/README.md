# Windows 桌面模拟器

本目录编译当前工程中的真实 LVGL 9.5.0 页面和流程。主线画布为 800×480，功能 5 进入后动态切换为 480×800 顺时针旋转 90° 的整屏竖屏；Windows 窗口可缩放，键盘与鼠标经 LVGL 输入设备进入应用。模拟器源码和构建配置均在本目录。

## 快速使用

1. 双击 [启动模拟器.cmd](启动模拟器.cmd)，进入五项主菜单。
2. 双击 [运行测试.cmd](运行测试.cmd)，自动构建、运行隐显/运动/校准三套原生 C 逻辑测试及 W01～W13 图形回归（含 W06R、W12N 补充用例），并生成 [测试报告.md](测试报告.md)。
3. 仅首次安装或重建环境时，在 PowerShell 执行 `pc_sim\setup.ps1`。本机已配置，重复启动会检查源文件时间，复用已安装工具及可执行文件。

可执行文件位于 [build/shooting_simulator_pc.exe](build/shooting_simulator_pc.exe)。输出在 `out/<运行编号>/`，包括 `results.json`、`run.log`、各用例日志、构建日志和真实截图。手动截图保存至 `out/manual/`。

| 输入 | 操作 |
| --- | --- |
| 方向键、A/B/C/D | 对应原遥控器摇杆和字母键 |
| Enter 或 O | 确认 |
| Esc | 返回上一级 |
| 鼠标左键点击/拖动 | 对应触屏操作 |
| F12 | 保存当前 LVGL 画面 |
| 窗口关闭按钮 | 正常退出 |

一键测试默认运行完整套件，包括约24秒的真实时钟窗口测试。单例执行示例（从任意目录均可用绝对路径）：

```powershell
& 'D:\sheji\shooting_simulator\pc_sim\运行测试.cmd' --case W05
```

每个用例独立进程，失败会保存日志，断言失败会保存最后画面；其他用例继续运行。全部必测项通过退出码0，失败或构建阻塞返回非0。报告的时间为宿主机耗时，虚拟时间和实际刷新记录见对应日志。

## 本机依赖与复现

MSYS2 官方镜像连接超时，GitHub 域名解析失败；尝试 Zig 0.15.2 包下载时发生读超时。本阶段采用计划允许的 Windows 原生 GDI + LVGL 内存帧缓冲后端，使用项目内隔离的 TinyCC 0.9.28rc（tccbox 2025.10.27，x64 Windows）。[TinyCC 包来源](https://pypi.org/project/tccbox/)｜[MSYS2 官方安装文档](https://www.msys2.org/docs/installer/)。

- 本机 Python 3.11.15、CMake 4.0.3、Ninja 1.12.1 复用 ESP-IDF 现有工具路径。
- LVGL 使用工程已下载的 `managed_components/lvgl__lvgl` 9.5.0 C 源码。由于 TinyCC 是 C 编译器，独立 CMake 入口调用本目录的 C-only 构建脚本；不编译 ESP 平台入口及实际 BLE。
- FreeType 2.14.3 使用现有 Codex 原生 Poppler 运行库，头文件来自工程原 FreeType 组件。其 DLL 和所需依赖仅复制到模拟器构建目录。可在其他同类本机环境通过临时 `PC_SIM_FREETYPE_DIR` 指定含 freetype.dll、libpng16.dll、zlib.dll、vcruntime140.dll 的原生 x64 DLL 目录。
- PNG 使用 LVGL 自带 LodePNG，A: 读文件驱动映射至工程原资源目录。FreeType 从同目录读取 MiSans 字体。运行版本和 DLL 哈希见 `build/versions.json`。
- 工具缓存位于 `tools/`，无系统 PATH 改动，已安装后可离线运行。首次缺工具时 `setup.ps1` 会准备固定版本 TinyCC，缺其他本地依赖会指出具体路径。

## 常见故障

- 运行失败：执行 `setup.ps1`，检查控制台中的缺失文件或构建错误。
- 字体/PNG不可读：核对工程 `main/assets` 与其 MiSans/ttf 子目录，检查缺图错误页。W12 仅使用临时副本作故障验证。
- 显示缩放：程序设置自身 DPI 感知，窗口实际像素与 LVGL 逻辑坐标按客户区比例映射。W01 实际验证 800×480 和 1000×600 两种客户区。
- 首次真实计时用例需要约24秒，其余由同源虚拟时钟自动快进，截图仍通过实际 LVGL 帧缓冲绘制。

## 与固件的隔离

PC 复用主业务源码与 `main/assets` 当前 7 项资源（胸环靶、准星、5 张隐显/运动靶图、MiSans 字体），使用独立的 CMake、平台适配头文件和 PC 构建目录。Windows 显示为 XRGB8888、LodePNG、桌面 FreeType；板端使用自身的 RGB/PSRAM/Flash 和解码驱动。溢出、长按、退出、统计与资源错误由真实 LVGL 页面验证，硬件颜色、物理尺寸、实际 BLE 上报和触屏偏移、设备内存/帧率及看门狗由 COM3 实机验证补足。

最终 `final-release2` 全量回归：13 个图形用例、3 个逻辑用例全部通过。实机结果与最终固件哈希见仓库根目录 `README.md` 及外置 `P9-串口实机验证记录.md`；P6/P8 历史归档保留不动。

W03 核对白底、后圈 14 px、前圈椭圆 12 px、联动胸环靶 450×450 px、移动缩放拖动和联动状态；W04 核对白底 78 px 黑圆、39 px 边界、白底回看、圆靶/胸环靶共用最小包围圆结果、48 px 等级主行、三项误差、重置，以及优秀/良好/及格/不及格四档真实页面截图。W05/W06 核对功能 5 顺时针竖屏、满幅靶图、轻第二段统一 `chest_target.png` 和 52×104 px 随机头像；W13 核对胸环靶校准持续摇杆 6 px/步、松手即停与触屏即时重定位。校准模块另由 `calibration_score_test.exe` 覆盖重复点、共线、直角/钝角/锐角、3/5/8 mm 精确边界、P1 排除、顺序/平移和屏幕极值。
