# 射击训练模拟器（第二版）

基于 ESP32-S3、800×480 RGB 屏、GT911 触屏和 LOOKBON 蓝牙遥控器的射击训练模拟器固件。工程同时提供 Windows 桌面模拟器、自动化回归和实机串口验证工具。

本工程已包含第一版联动瞄准与四点校准，以及第二版客户确认的新增功能和现场修复。`第一版发货说明.md` 仅作为第一版基线资料保留。

## 当前功能

主菜单共五项：

1. **联动瞄准模拟**：白底界面；后准星圈加粗、缩放步长 12 px，前准星外沿完整落入后圈内孔才显示绿色“已瞄准”；按 O 后显示 450×450 px 联动胸环靶并进入联动状态。
2. **圆靶四点校准**：白底 78 px 实心黑圆，依次保存 P1～P4，回看后按最小包围圆算法计算等级与三项误差。
3. **胸环靶四点校准**：采集流程和成绩算法与圆靶共用，背景为 300×300 px 胸环靶；摇杆连续输入每步 6 px，松手立即停止。
4. **运动目标**：训练/考试两种模式，块状跑步靶左右横穿，支持暂停/继续、O 键反馈、空档判脱靶和成绩汇总。
5. **隐显目标**：步、轻、狙三种自动流程。从子菜单起整屏逻辑尺寸为 480×800，按顺时针旋转 90° 输出到物理 800×480 面板，退出恢复横屏；“步/轻”半身、胸环、头靶均为满屏竖版，“轻”第二段统一使用 `main/assets/chest_target.png` 放大，“狙”为 52×104 px 左右半屏随机头像。

详细按键与操作说明见外置文档 `D:\sheji\新需求\射击训练模拟器使用说明书.md`。固件不保存历史成绩。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `main/` | 应用入口、主菜单、五项功能、共享校准算法、远程 HID 与测试通道 |
| `main/assets/` | 固件资源（胸环靶、准星、5 张隐显/运动靶图、MiSans 字体，共 7 项） |
| `common/hw_init/` | LCD、PSRAM、GT911 触屏、按键与显示初始化 |
| `patches/esp_lvgl_adapter_0.5.0/` | 受版本管理的适配层补丁片段 |
| `pc_sim/` | Windows LVGL 9.5 模拟器、图形回归、说明与测试报告 |
| `tests/` | 原生逻辑测试、实机协议/定向验证和历史归档校验脚本 |
| `build/` | 固件构建目录与历史离线验证产物（不进入版本库） |

### 依赖组件补丁

`managed_components/` 由 ESP-IDF 组件管理器生成并被 `.gitignore` 忽略。`main/CMakeLists.txt` 在配置阶段幂等地为 `espressif/esp_lvgl_adapter` 0.5.0 注入以下修改，新克隆工程首次构建会自动完成，无需手工改组件缓存：

- RGB 绘制缓冲使用 PSRAM；
- 仅在测试固件中启用前缓冲截取钩子；
- 运行期显示旋转接口与旋转后的触摸坐标换算（功能 5 竖屏依赖）。

## 构建固件

本机 ESP-IDF 6.1.1 位于 `C:\esp\v6.1.1`。在 PowerShell 中加载环境后构建：

```powershell
. C:\esp\v6.1.1\esp-idf\export.ps1
idf.py -B build/p9_production build
```

生产固件默认 `APP_ENABLE_DEVICE_VERIFY=0`，不包含串口截图/按键注入通道。测试固件单独构建：

```powershell
idf.py -B build/p9_device_verify -DAPP_ENABLE_DEVICE_VERIFY=1 build
```

烧录使用 `idf.py -B build/p9_production -p COM3 flash`，或按 `build/p9_production/flasher_args.json` 仅更新变化的应用/资源分区。量产设备应烧录生产构建，验证完成后确认串口无 `@DVREADY` 与 panic。

最终生产构建（2026-12-29）：

| 镜像 | 大小 | SHA-256 |
| --- | ---: | --- |
| `shooting_simulator.bin` | 1,865,392 B | `2064CDB338EC9BEDA7468125941133985FD7F8F0D8CDF1F5D2980F5B99CA0A57` |
| `assets.bin` | 8,295,114 B | `DF83A838D3471908AC41D37B4947ED0DA51A42B871B1D3CAB36DDC9CA87EE137` |

## Windows 模拟器与测试

- 双击 `pc_sim\启动模拟器.cmd` 启动桌面模拟器。
- 双击 `pc_sim\运行测试.cmd` 或执行 `python pc_sim\run_tests.py --run-id local` 运行三套原生 C 逻辑测试与 W01～W13 图形回归。
- 测试说明见 `pc_sim/README.md`，最近一次完整结果见 `pc_sim/测试报告.md`。

最终回归 `final-release2`：13 个图形用例、3 个逻辑用例全部通过，0 失败。

实机验证脚本：

- `python tests\device_verify.py --port COM3 --out pc_sim\out\<编号>`：测试固件下的通用实机检查与真实前缓冲截图。
- `python tests\reveal_chest_device_check.py --port COM3 --out pc_sim\out\<编号>`：进入功能 5“轻”并等待第二段，核对胸环靶放大显示。
- 历史 P6/P8 归档校验：`python tests\verify_release.py`、`python tests\verify_p8_release.py`。已退役的 `reveal_chest_placeholder.png` 对历史归档的比对从基线提交 `a680d24` 读取。

## 当前验证结论

- PC `final-release2`：W01～W13、W06R、W12N 与 reveal/motion/calibration 逻辑测试全部通过。
- COM3 旋转专项 `p9-rotate-device-4`：46 项检查、22 张真实前缓冲截图通过。
- COM3 胸环靶定向 `reveal-chest-device`：3 项检查、3 张真实前缓冲截图通过，逻辑绿色范围 `(48,70)-(434,773)`。
- 生产资源包移除未使用的旧占位图后已重新烧录至 `0x410000`，`Hash of data verified`；启动日志显示 7 项资源正常加载，无 `@DVREADY`、无 panic。
- 实体遥控器全功能、GT911 实触、断线重连、现场标定与 Q10 规则仍按实机验收清单在客户现场确认。
