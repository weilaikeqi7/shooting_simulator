"""Read-only P6 verification of baseline functions and matched firmware images."""

import argparse
import hashlib
from pathlib import Path
import re
import shlex
import struct
import subprocess


BASELINE = "a680d24"
ROOT = Path(__file__).resolve().parents[1]
ASSETS = {
    "chest_target.png": "chest_target.png",
    "front_sight.png": "front_sight.png",
    "MiSans-Regular.ttf": "MiSans/ttf/MiSans-Regular.ttf",
    "motion_runner_placeholder.png": "motion_runner_placeholder.png",
    "reveal_chest_placeholder.png": "reveal_chest_placeholder.png",
    "reveal_half_placeholder.png": "reveal_half_placeholder.png",
    "reveal_head_placeholder.png": "reveal_head_placeholder.png",
    "reveal_portrait_placeholder.png": "reveal_portrait_placeholder.png",
}


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def baseline_file(path):
    return subprocess.check_output(["git", "show", f"{BASELINE}:{path}"], cwd=ROOT)


def asset_source_bytes(name):
    path = ROOT / "main/assets" / ASSETS[name]
    if path.is_file():
        return path.read_bytes()
    # reveal_chest_placeholder.png was retired from the firmware after P8;
    # historical P6/P8 archives still carry it, so verify those from baseline.
    return baseline_file(f"main/assets/{ASSETS[name]}")


def function_body(source, name):
    pattern = rf"^static[^\n;]*\b{re.escape(name)}\([^;{{}}]*\)\s*\{{.*?^\}}"
    match = re.search(pattern, source, re.MULTILINE | re.DOTALL)
    require(match, f"Function not found: {name}")
    return match.group(0)


def verify_legacy():
    source_path = "main/shooting_app.c"
    original = baseline_file(source_path).decode("utf-8").replace("\r\n", "\n")
    current = (ROOT / source_path).read_text(encoding="utf-8")
    names = (
        "isqrt32", "px_to_mm10", "format_mm", "clamp_i32",
        "aim_is_aligned", "aim_apply_pos", "aim_update",
        "create_front_sight", "show_aim_fixed_target", "load_aim_scene",
        "four_point_target_default", "clamp_circle_target", "clamp_chest_target",
        "target_apply_pos", "animate_chest_target_to_pos", "update_cal_status",
        "draw_round_target", "create_chest_target_obj", "draw_chest_target",
        "create_cal_base", "load_cal_scene", "mark_saved_point",
        "show_saved_points", "show_score", "save_current_point", "move_target",
        "normalize_aim_key", "normalize_cal_key", "handle_aim_key", "handle_cal_key",
    )
    for name in names:
        require(function_body(current, name) == function_body(original, name),
                f"Baseline function changed: {name}")
    for name in ("chest_target.png", "front_sight.png", "MiSans-Regular.ttf"):
        path = f"main/assets/{ASSETS[name]}"
        require((ROOT / path).read_bytes() == baseline_file(path),
                f"Baseline resource changed: {name}")
    for path in ("partitions.csv", "sdkconfig.defaults", "main/idf_component.yml",
                 "dependencies.lock"):
        require((ROOT / path).read_bytes().replace(b"\r\n", b"\n") ==
                baseline_file(path).replace(b"\r\n", b"\n"), f"Baseline config changed: {path}")
    print(f"PASS: {len(names)} legacy functions and three legacy resources match {BASELINE}")


def verify_assets(path):
    data = path.read_bytes()
    magic, version, name_len, count, checksum, data_len = struct.unpack_from("<4s5I", data)
    require(magic == b"MMAP" and version == 0x00010000, "Invalid asset header/version")
    require(count == len(ASSETS) and data_len == len(data) - 32, "Invalid asset count/length")
    require(sum(data[32:]) & 0xFFFF == checksum, "Asset checksum mismatch")
    entry_size = name_len + 12
    payload_start = 32 + count * entry_size
    expected_offset = 0
    seen = set()
    for i in range(count):
        start = 32 + i * entry_size
        name = data[start:start + name_len].split(b"\0", 1)[0].decode("utf-8")
        require(name in ASSETS and name not in seen, f"Unexpected asset: {name}")
        size, offset, width, height = struct.unpack_from("<IIHH", data, start + name_len)
        require(offset == expected_offset, f"Invalid resource offset: {name}")
        begin = payload_start + offset
        require(data[begin:begin + 2] == b"ZZ", f"Missing resource marker: {name}")
        payload = data[begin + 2:begin + 2 + size]
        require(payload == asset_source_bytes(name),
                f"Asset differs from source: {name}")
        if name.endswith(".png"):
            require(payload[:8] == b"\x89PNG\r\n\x1a\n", f"Invalid PNG: {name}")
            require(struct.unpack_from(">II", payload, 16) == (width, height),
                    f"PNG dimensions differ: {name}")
        seen.add(name)
        expected_offset += size + 2
        print(f"  {name}: {size:,} B, {width}x{height}")
    require(seen == ASSETS.keys(), "Missing resource")
    require(payload_start + expected_offset == len(data), "Unexpected resource trailing data")
    print(f"PASS: {count} asset payloads, metadata, dimensions and checksum")


def verify_partitions(path):
    data = path.read_bytes()
    entries = {}
    for start in range(0, len(data), 32):
        magic, kind, subtype, offset, size, label, flags = struct.unpack_from("<HBBII16sI", data, start)
        if magic == 0xEBEB:
            require(hashlib.md5(data[:start]).digest() == data[start + 16:start + 32],
                    "Partition-table MD5 mismatch")
            break
        require(magic == 0x50AA, "Invalid partition table entry")
        entries[label.rstrip(b"\0").decode()] = (kind, subtype, offset, size, flags)
    else:
        raise RuntimeError("Missing partition-table checksum")
    require(entries["factory"] == (0, 0, 0x10000, 0x400000, 0), "Unexpected application partition")
    require(entries["assets"] == (1, 0x81, 0x410000, 0xA00000, 0), "Unexpected assets partition")
    for _, _, offset, size, _ in entries.values():
        require(offset + size <= 0x1000000, "Partition exceeds 16 MB Flash")
    print("PASS: 16 MB partition layout and MD5")


def verify_build(build):
    sdkconfig = (ROOT / "sdkconfig").read_text(encoding="utf-8")
    require('CONFIG_IDF_TARGET="esp32s3"' in sdkconfig and
            'CONFIG_ESPTOOLPY_FLASHSIZE="16MB"' in sdkconfig, "Unexpected target or flash size")
    options, *lines = (build / "flash_args").read_text(encoding="utf-8").splitlines()
    args = shlex.split(options)
    require("--flash-size" in args and args[args.index("--flash-size") + 1] == "16MB",
            "Flash arguments do not specify 16 MB")
    files = {}
    for line in lines:
        offset, path = line.split(maxsplit=1)
        files[int(offset, 16)] = build / path
    require(set(files) == {0, 0x8000, 0x10000, 0x410000}, "Unexpected flash image offsets")
    limits = {0: 0x8000, 0x8000: 0x1000, 0x10000: 0x400000, 0x410000: 0xA00000}
    for offset, path in sorted(files.items()):
        data = path.read_bytes()
        require(0 < len(data) <= limits[offset], f"Image exceeds partition: {path}")
        if offset in (0, 0x10000):
            require(data[0] == 0xE9, f"Invalid ESP image header: {path}")
        print(f"0x{offset:06X} {len(data):,} B {hashlib.sha256(data).hexdigest()} {path}")
    verify_partitions(files[0x8000])
    verify_assets(files[0x410000])
    print("PASS: application and resources fit their partitions and share the verified flash_args")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, default=ROOT / "build/p6_verify")
    args = parser.parse_args()
    verify_legacy()
    verify_build(args.build.resolve())


if __name__ == "__main__":
    main()
