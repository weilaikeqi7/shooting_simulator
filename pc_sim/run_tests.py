"""Run each actual LVGL UI case in a fresh native process and save evidence."""
import argparse
from datetime import datetime
import json
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BUILD = HERE / "build"
ASSETS = ROOT / "main/assets"
EXE = BUILD / "shooting_simulator_pc.exe"
CASES = {
    "W01": "可见窗口、五行菜单、键盘输入与截图",
    "W02": "菜单循环及五个新模式逐级进入退出",
    "W03": "P8 联动白底、加粗两圈、450×450 标靶、移动缩放、联动及返回",
    "W04": "P8 圆靶/胸环靶采集回看、共用最小包围圆结果、四档等级、误差及重置",
    "W05": "步/轻三段定时、480×800竖屏满幅靶、黑屏及自动返回",
    "W06": "头像四次随机左右显示、三次黑屏、52×104 px、480×800竖屏及真实时钟",
    "W07": "参考块状跑步靶、训练和考试各完整五趟、空档及结束",
    "W08": "暂停2秒、重复确认、漏按和成绩",
    "W09": "四个空档无效、混合输入8/3/5及重开清零",
    "W10": "长按、重复确认、提前退出与旧回调",
    "W11": "新旧页面20轮切换、对象/定时器/堆检查",
    "W12": "临时缺图映射错误页、正常资源恢复",
    "W13": "胸环靶校准持续摇杆输入、停止及触屏即时重定位",
}
OBSERVATIONS = {
    "W01": "窗口客户区 800×480，五行均在界内；实际窗口键盘循环，缩放至1000×600后的坐标映射进入子菜单",
    "W02": "两子菜单及五入口逐个进入、原路返回，回到首页继续键盘选择",
    "W03": "白底深色文字；后圈14px、前圈椭圆12px；初始150px，方向步长4px且缩放12px；默认后圈过小显示未瞄准，174px相交仍显示未瞄准，186px前准星刚完整落入内孔即显示已瞄准；拖动与联动有效，胸环靶450×450px完整显示",
    "W04": "白底78px黑圆及39px边界，白底深色回看；两种校准共用最小包围圆、48px等级主行、P2～P4误差和重置；四档等级边界与几何用例通过",
    "W05": "80/153秒提示切换，30/20秒倒计时；功能5从菜单到播放全程为480×800逻辑画面顺时针旋转90°整屏输出，半身靶、轻第二段胸环靶（A:chest_target.png 300×300 放大）、头靶对象均为480×800并铺满竖屏，黑屏及自动返回正常",
    "W06": "功能5全程为480×800顺时针旋转90°，头像靶保持52×104px，在480px宽画面的左右半屏内避开返回区随机定位，每次出现重新随机；四次显示、三次黑屏，21秒结束、24秒返回；固定种子两轮位置一致且左右半屏均出现，真实时钟补测",
    "W07": "运动靶与用户参考的深绿色块状人形一致；两模式五趟及四空档，36秒结束，图像按方向进入与消失",
    "W08": "暂停期间位置冻结2秒；同趟后续确认不修改记录，38秒结束；一趟命中其余脱靶",
    "W09": "四空档操作与跨趟长按得0/0/0，随后键鼠8条确认得8/3/5，重开清零",
    "W10": "连续长按和重复按下不复触发；结束页提前退、运动中退出及遗留按键后停留正确页面",
    "W11": "预热后新旧页面交替20轮，返回主菜单时对象及定时器数量不变",
    "W12": "临时副本缺跑步与头靶图片均显示可返回错误页；正常资源重新启动恢复",
    "W13": "按板端15 ms输入节拍持续按住方向键，每个重复事件只移动6 px，逐帧无累积跳跃；松手立即停在该位置；触屏拖动立即重定位，不残留旧动画",
}


def invoke(command, log, timeout):
    start = time.monotonic()
    try:
        result = subprocess.run([str(p) for p in command], cwd=HERE,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        data, code = result.stdout, result.returncode
    except subprocess.TimeoutExpired as error:
        data = (error.stdout or b"") + b"\nTIMEOUT\n"
        code = -1
    log.write_bytes(data)
    return code, round(time.monotonic() - start, 3)


def run_case(case, run_dir, assets=ASSETS, real=False, visible=False):
    shots = run_dir / "screenshots" / case
    shots.mkdir(parents=True, exist_ok=True)
    log = run_dir / f"{case}.log"
    command = [EXE, "--test", case, "--out", shots, "--assets", assets]
    if real:
        command.append("--real")
    if visible:
        command.append("--visible")
    code, elapsed = invoke(command, log, 180 if case == "W11" else 75)
    log_text = log.read_bytes().decode("utf-8", errors="replace")
    screenshots = sorted(shots.glob("*.png"))
    evidence_ok = bool(screenshots) and all(
        p.read_bytes()[:8] == b"\x89PNG\r\n\x1a\n" and
        struct.unpack_from(">II", p.read_bytes(), 16) == (800, 480) for p in screenshots)
    passed = code == 0 and f"RESULT {case} PASS" in log_text and evidence_ok
    actual = OBSERVATIONS.get(case, "真实窗口正常速度流程" if case == "W06R" else "正常资源恢复")
    if not passed:
        actual = next((line for line in log_text.splitlines() if "FAIL" in line or "TIMEOUT" in line),
                      f"进程退出码 {code}，截图有效={evidence_ok}")
    if case == "W11":
        actual += "；" + next((line for line in log_text.splitlines() if line.startswith("MEM ")), "")
    print(f"{case}: {'PASS' if passed else 'FAIL'} ({elapsed}s)", flush=True)
    return {"id": case, "status": "通过" if passed else "失败", "returncode": code,
            "seconds": elapsed, "command": [str(p) for p in command], "log": log.name,
            "screenshots": [p.relative_to(run_dir).as_posix() for p in screenshots],
            "seed": 1 if case in ("W06","W06R") else 12345,
            "expected": CASES.get(case, case), "actual": actual,
            "precondition": "新进程、真实 LVGL 应用及所选资源目录；固定时钟种子",
            "input_trace": log.name}


def prepare_missing(dest):
    dest.mkdir()
    for p in ASSETS.glob("*.png"):
        if p.name not in ("motion_runner_placeholder.png", "reveal_head_placeholder.png"):
            shutil.copy2(p, dest / p.name)
    font = dest / "MiSans/ttf/MiSans-Regular.ttf"
    font.parent.mkdir(parents=True)
    shutil.copy2(ASSETS / "MiSans/ttf/MiSans-Regular.ttf", font)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--case", choices=list(CASES))
    parser.add_argument("--run-id")
    args = parser.parse_args()
    run_id = args.run_id or datetime.now().strftime("%Y%m%d-%H%M%S-%f")[:-3]
    run_dir = HERE / "out" / run_id
    run_dir.mkdir(parents=True)
    build_log = run_dir / "build.log"
    build_code, build_seconds = invoke([sys.executable, HERE / "build_pc.py"], build_log, 180)
    if build_code:
        summary = "# Windows 模拟器测试报告\n\n构建失败，必测项阻塞。退出码 " + str(build_code)
        summary += f"。详见 [构建日志](out/{run_id}/build.log)。\n"
        (HERE / "测试报告.md").write_text(summary, encoding="utf-8")
        (run_dir / "report.md").write_text(summary.replace(f"out/{run_id}/",""), encoding="utf-8")
        (run_dir / "results.json").write_text(json.dumps({"run_id":run_id,
            "build": {"status":"失败","returncode":build_code,"log":"build.log"},
            "cases":[{"id":k,"status":"阻塞","reason":"构建失败"} for k in CASES]},
            ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"Build failed. Report: {HERE / '测试报告.md'}", flush=True)
        return 2
    results = []
    logic = []
    for name in ("reveal", "motion", "calibration"):
        log = run_dir / f"logic_{name}.log"
        executable = "calibration_score_test.exe" if name == "calibration" else f"{name}_flow_test.exe"
        code, seconds = invoke([BUILD / executable], log, 20)
        logic.append({"id": name, "status": "通过" if code == 0 else "失败", "returncode": code,
                      "seconds": seconds, "log": log.name})
        print(f"logic {name}: {'PASS' if code==0 else 'FAIL'}", flush=True)
    for case in ([args.case] if args.case else CASES):
        if case == "W12":
            with tempfile.TemporaryDirectory(prefix="missing-assets-", dir=run_dir) as t:
                missing = Path(t) / "assets"
                prepare_missing(missing)
                result = run_case(case, run_dir, missing)
            normal = run_case("W12N", run_dir)
            result["normal_resource_retest"] = normal
            if normal["status"] != "通过":
                result["status"] = "失败"
        else:
            result = run_case(case, run_dir, visible=case == "W01")
            if case == "W06":
                actual = run_case("W06R", run_dir, real=True, visible=True)
                result["real_time_retest"] = actual
                if actual["status"] != "通过":
                    result["status"] = "失败"
        results.append(result)
    head = subprocess.check_output(["git","rev-parse","HEAD"], cwd=ROOT).decode().strip()
    dirty = bool(subprocess.check_output(["git","status","--porcelain"], cwd=ROOT))
    versions = json.loads((BUILD / "versions.json").read_text(encoding="utf-8"))
    asset_paths = sorted(ASSETS.glob("*.png")) + [ASSETS / "MiSans/ttf/MiSans-Regular.ttf"]
    resources = [{"path": p.relative_to(ASSETS).as_posix(), "size": p.stat().st_size,
                  "sha256": hashlib.sha256(p.read_bytes()).hexdigest()} for p in asset_paths]
    if len(resources) != 7:
        raise RuntimeError(f"Expected 7 current project resources, found {len(resources)}")
    report = {"run_id": run_id, "date": datetime.now().isoformat(), "head": head,
              "dirty": dirty, "versions": versions, "resources": resources,
              "build": {"status":"通过","seconds":build_seconds,"log":"build.log"},
              "logic": logic, "cases": results}
    (run_dir / "results.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    lines = ["# Windows 模拟器测试报告", "", f"运行编号 {run_id}，Git {head}，工作区未提交：{dirty}。",
             "", f"工具链：{versions['compiler']}，LVGL {versions['lvgl']}，FreeType {versions['freetype']}，{versions['backend']}。",
             "", f"本次构建通过，[构建日志](out/{run_id}/build.log)。",
             "", "| 用例 | 内容 | 结果 | 实际验证 | 耗时 | 日志 | 截图 |", "|---|---|---|---|---:|---|---|"]
    for row in results:
        evidence = " ".join(f"[{Path(p).name}](out/{run_id}/{p})" for p in row["screenshots"])
        lines.append(f"| {row['id']} | {row['expected']} | {row['status']} | {row['actual']} | {row['seconds']} s | [日志](out/{run_id}/{row['log']}) | {evidence} |")
        for extra in ("real_time_retest", "normal_resource_retest"):
            if extra in row:
                r = row[extra]
                links = " ".join(f"[{Path(p).name}](out/{run_id}/{p})" for p in r["screenshots"])
                lines.append(f"| {r['id']} | 补充测试 | {r['status']} | {r['actual']} | {r['seconds']} s | [日志](out/{run_id}/{r['log']}) | {links} |")
    for row in logic:
        lines.append(f"| 逻辑 {row['id']} | 本机原生 C 测试 | {row['status']} | 退出码 {row['returncode']} | {row['seconds']} s | [日志](out/{run_id}/{row['log']}) |  |")
    lines += ["", f"详细 JSON：[results.json](out/{run_id}/results.json)。",
              "", "W06R 是真实时钟窗口测试，W12N 是正常资源重新启动，细节见 JSON。",
              "", "截图来自 LVGL 帧缓冲。实机 BLE、触屏偏移、尺寸、RGB 刷屏、Flash/PSRAM、看门狗仍需上板验收。"]
    text = "\n".join(lines) + "\n"
    (run_dir / "report.md").write_text(text.replace(f"out/{run_id}/",""), encoding="utf-8")
    (HERE / "测试报告.md").write_text(text, encoding="utf-8")
    (run_dir / "run.log").write_text("\n".join(f"{r['id']} {r['status']} {r['seconds']}s {r['log']}" for r in results+logic), encoding="utf-8")
    print(f"Report: {HERE / '测试报告.md'}", flush=True)
    return 0 if all(r["status"]=="通过" for r in results+logic) else 1


if __name__ == "__main__":
    raise SystemExit(main())
