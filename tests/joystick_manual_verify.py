"""实机验证 LOOKBON 摇杆：实体推动后可移动，松手后位置保持不动。"""

import argparse
import json
from pathlib import Path
import sys
import time

import numpy as np

from device_verify import DeviceLink


def find_circle_center(image, path):
    image.save(path)
    pixels = np.asarray(image)
    region = pixels[70:420, 40:760]
    mask = (region[:, :, 0] < 55) & (region[:, :, 1] < 55) & (region[:, :, 2] < 55)
    ys, xs = np.where(mask)
    if len(xs) == 0:
        raise RuntimeError("未找到黑色校准圆")
    x1, x2 = int(xs.min()) + 40, int(xs.max()) + 40
    y1, y2 = int(ys.min()) + 70, int(ys.max()) + 70
    return {
        "x1": x1,
        "y1": y1,
        "x2": x2,
        "y2": y2,
        "cx": (x1 + x2) / 2,
        "cy": (y1 + y2) / 2,
    }


def distance(a, b):
    return ((a["cx"] - b["cx"]) ** 2 + (a["cy"] - b["cy"]) ** 2) ** 0.5


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="COM3")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    dev = DeviceLink(args.port, 115200)
    try:
        dev.wait_ready(15)
        time.sleep(0.7)
        dev.ping()
        dev.key("DOWN")
        time.sleep(0.15)
        dev.key("O")
        time.sleep(0.8)

        before, meta0 = dev.screenshot()
        baseline = find_circle_center(before, out / "01_before.png")
        print("BASELINE " + json.dumps(baseline, ensure_ascii=False), flush=True)
        print("PLEASE_MOVE_AND_RELEASE", flush=True)
        input()

        time.sleep(0.15)
        after, meta1 = dev.screenshot()
        released = find_circle_center(after, out / "02_after_release.png")
        time.sleep(1.2)
        later, meta2 = dev.screenshot()
        stable = find_circle_center(later, out / "03_one_second_later.png")

        result = {
            "baseline": baseline,
            "after_release": released,
            "one_second_later": stable,
            "moved_px": distance(baseline, released),
            "drift_px": distance(released, stable),
            "frames": [meta0["frame_seq"], meta1["frame_seq"], meta2["frame_seq"]],
        }
        (out / "result.json").write_text(
            json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8"
        )
        print("RESULT " + json.dumps(result, ensure_ascii=False), flush=True)
    finally:
        dev.close()


if __name__ == "__main__":
    main()
