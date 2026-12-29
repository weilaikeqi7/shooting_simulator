"""Read-only verification of P8 behavior scope, regression evidence and packages."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zipfile

from verify_release import (BASELINE, ROOT, baseline_file, function_body, require,
                            verify_build)


P6_ARCHIVE = ROOT / "build/p6_verify/shooting_simulator_v2_P6_firmware.zip"
P6_ARCHIVE_SHA256 = "4c8cb76bb852178091fe7a93c7a776a4fb9f5c94be1165ec4ce48550bb8b9b01"
P6_RECORDED_HASHES = {
    "flash_args": "d48f13faf1edc408ef98d93c5a5145af7fdd5f2ce03cb91f138ce2d76d5067f7",
    "bootloader/bootloader.bin":
        "54f8247e9ec4c38e5710eecf4037eb1a2744dbf70d29ea0282ef48cdee9050ff",
    "partition_table/partition-table.bin":
        "8cea34a05e2087c9b52bcfbf41dd39e70856a6cfca6250b0979f8d66736c8fe7",
    "shooting_simulator.bin":
        "d8417113c53fbcc810c485305eeda7ed1fd3bbfea25e289bcf4f710d6149e927",
    "mmap_build/mmap_assets/assets/assets.bin":
        "c685a596760d51d77d365a372dbc5a8dacdd7eef9c39310e47c2e076c5f7e775",
}
P8_REQUIRED_SHOTS = (
    "W03/W03_aim_initial.png",
    "W03/W03_aim_linked.png",
    "W04/W04_circle_collect.png",
    "W04/W04_circle_points.png",
    "W04/W04_chest_collect.png",
    "W04/W04_chest_points.png",
    "W04/W04_circle_excellent_result.png",
    "W04/W04_chest_good_result.png",
    "W04/W04_circle_pass_result.png",
    "W04/W04_chest_fail_result.png",
)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def verify_p8_source():
    source_path = "main/shooting_app.c"
    original = baseline_file(source_path).decode("utf-8").replace("\r\n", "\n")
    current = (ROOT / source_path).read_text(encoding="utf-8")
    changed = (
        "aim_is_aligned", "aim_apply_pos", "aim_update", "create_front_sight",
        "show_aim_fixed_target", "load_aim_scene", "draw_round_target",
        "create_cal_base", "mark_saved_point", "show_saved_points", "show_score",
    )
    unchanged = (
        "clamp_i32", "four_point_target_default", "clamp_circle_target",
        "clamp_chest_target", "target_apply_pos", "animate_chest_target_to_pos",
        "update_cal_status", "create_chest_target_obj", "draw_chest_target",
        "load_cal_scene", "save_current_point", "move_target", "normalize_aim_key",
        "normalize_cal_key", "handle_aim_key", "handle_cal_key",
    )
    for name in changed:
        require(function_body(current, name) != function_body(original, name),
                f"Expected P8 change missing: {name}")
    for name in unchanged:
        require(function_body(current, name) == function_body(original, name),
                f"Unexpected change outside P8 behavior: {name}")
    for legacy_helper in ("isqrt32", "px_to_mm10", "format_mm"):
        require(not re.search(rf"\b{legacy_helper}\s*\(", current),
                f"Legacy averaging helper still present: {legacy_helper}")
    markers = (
        r"#define PX_PER_CM\s+52\b",
        r"#define ROUND_TARGET_DIAM_PX\s+\(\(3 \* PX_PER_CM\) / 2\)",
        r"#define AIM_TARGET_SIZE_PX\s+450\b",
        r"#define AIM_PEEP_RING_WIDTH\s+14\b",
        r"#define AIM_FRONT_RING_WIDTH\s+12\b",
        r"calibration_score_compute\(s_saved_points\)",
        r"app_assets_score_font\(\)",
    )
    for marker in markers:
        require(re.search(marker, current), f"Missing P8 source marker: {marker}")
    score = (ROOT / "main/calibration_score.c").read_text(encoding="utf-8")
    require(re.search(r"#define CALIBRATION_PX_PER_CM\s+52\.0", score),
            "Calibration score must use 5.2 px/mm")
    header = (ROOT / "main/assets_init.h").read_text(encoding="utf-8")
    require(re.search(r"#define APP_SCORE_FONT_SIZE\s+48\b", header),
            "Result font is not configured at 48 px")
    cmake = (ROOT / "main/CMakeLists.txt").read_text(encoding="utf-8")
    require('"calibration_score.c"' in cmake, "Score module is not in the firmware build")
    for name in ("chest_target.png", "front_sight.png", "MiSans-Regular.ttf"):
        relative = {"chest_target.png": "chest_target.png",
                    "front_sight.png": "front_sight.png",
                    "MiSans-Regular.ttf": "MiSans/ttf/MiSans-Regular.ttf"}[name]
        path = f"main/assets/{relative}"
        require((ROOT / path).read_bytes() == baseline_file(path),
                f"Baseline resource changed: {name}")
    for path in ("partitions.csv", "sdkconfig.defaults", "main/idf_component.yml",
                 "dependencies.lock"):
        require((ROOT / path).read_bytes().replace(b"\r\n", b"\n") ==
                baseline_file(path).replace(b"\r\n", b"\n"),
                f"Baseline config changed: {path}")
    print(f"PASS: P8 changed {len(changed)} intended functions; {len(unchanged)} adjacent "
          "functions, three legacy resources and baseline configs match " + BASELINE)


def verify_pc_evidence(run_dir):
    run_dir = run_dir.resolve()
    results = json.loads((run_dir / "results.json").read_text(encoding="utf-8"))
    require(all(item["status"] == "通过" for item in results["logic"]),
            "A native logic suite failed")
    require({item["id"] for item in results["logic"]} ==
            {"reveal", "motion", "calibration"}, "Missing native logic suite")
    calibration_log = next(item["log"] for item in results["logic"]
                           if item["id"] == "calibration")
    require("PASS calibration_score: 58 checks" in
            (run_dir / calibration_log).read_text(encoding="utf-8"),
            "Calibration boundary test count is incomplete")
    require(all(item["status"] == "通过" for item in results["cases"]),
            "A Windows LVGL regression case failed")
    require(len(results["cases"]) == 12, "Expected W01-W12 results")
    for relative in P8_REQUIRED_SHOTS:
        path = run_dir / "screenshots" / relative
        data = path.read_bytes() if path.is_file() else b""
        require(data[:8] == b"\x89PNG\r\n\x1a\n" and
                struct.unpack_from(">II", data, 16) == (800, 480),
                f"Missing or invalid P8 screenshot: {relative}")
    report = (ROOT / "pc_sim/测试报告.md").read_text(encoding="utf-8")
    require(results["run_id"] in report, "Current PC report does not reference the full run")
    print(f"PASS: Windows LVGL W01-W12/W06R/W12N, three native suites and "
          f"{len(P8_REQUIRED_SHOTS)} required P8 screenshots")


def verify_archive(path, expected_names, recorded_archive=None,
                   recorded_members=None, compare_build=None):
    require(path.is_file(), f"Missing archive: {path}")
    data = path.read_bytes()
    if recorded_archive is not None:
        require(sha256(data) == recorded_archive,
                f"Recorded archive hash changed: {path.name}")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, f"Corrupt archive: {path.name}")
        require(set(archive.namelist()) == set(expected_names),
                f"Unexpected archive members: {path.name}")
        sums = archive.read("SHA256SUMS.txt").decode("ascii")
        parsed = {}
        for line in sums.splitlines():
            digest, name = line.split("  ", 1)
            parsed[name] = digest
        require(set(parsed) == set(expected_names) - {"SHA256SUMS.txt"},
                f"Checksum manifest members differ: {path.name}")
        for name, digest in parsed.items():
            payload = archive.read(name)
            require(sha256(payload) == digest, f"Archive checksum mismatch: {name}")
            if recorded_members is not None:
                require(digest == recorded_members[name],
                        f"Historical member changed: {name}")
            if compare_build is not None:
                require(payload == (compare_build / name).read_bytes(),
                        f"Archive differs from build output: {name}")
    print(f"PASS: {path.name} ({len(data):,} B), {sha256(data)}")


def verify_p8_archive(build):
    names = ("flash_args", "bootloader/bootloader.bin",
             "partition_table/partition-table.bin", "shooting_simulator.bin",
             "mmap_build/mmap_assets/assets/assets.bin", "SHA256SUMS.txt")
    verify_archive(build / "shooting_simulator_v2_P8_firmware.zip", names,
                   compare_build=build)
    external = (build / "SHA256SUMS.txt").read_bytes()
    with zipfile.ZipFile(build / "shooting_simulator_v2_P8_firmware.zip") as archive:
        require(archive.read("SHA256SUMS.txt") == external,
                "External SHA256SUMS.txt differs from archive manifest")


def verify_p6_history():
    names = tuple(P6_RECORDED_HASHES) + ("SHA256SUMS.txt",)
    verify_archive(P6_ARCHIVE, names, recorded_archive=P6_ARCHIVE_SHA256,
                   recorded_members=P6_RECORDED_HASHES,
                   compare_build=P6_ARCHIVE.parent)
    for name, recorded in P6_RECORDED_HASHES.items():
        require(sha256((P6_ARCHIVE.parent / name).read_bytes()) == recorded,
                f"Retained P6 build output changed: {name}")
    original_verifier = (ROOT / "tests/verify_release.py").read_text(encoding="utf-8")
    require('BASELINE = "a680d24"' in original_verifier,
            "Historical P6 source verifier was replaced")
    print("PASS: P6 archive, five recorded member hashes and historical verifier retained")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, default=ROOT / "build/p8_verify")
    parser.add_argument("--test-run", type=Path,
                        default=ROOT / "pc_sim/out/p8.3-final")
    parser.add_argument("--skip-history", action="store_true")
    parser.add_argument("--skip-pc", action="store_true")
    args = parser.parse_args()
    build = args.build.resolve()
    verify_p8_source()
    verify_build(build)
    verify_p8_archive(build)
    if not args.skip_history:
        verify_p6_history()
    if not args.skip_pc:
        verify_pc_evidence(args.test_run)
    print("PASS: P8 offline release verification complete")


if __name__ == "__main__":
    main()
