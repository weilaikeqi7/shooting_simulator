"""Verify on board that function 5 light stage 2 uses chest_target.png full screen."""

import argparse
from pathlib import Path
import time

import numpy as np
from PIL import Image

from device_verify import DeviceLink, ProtocolError, Suite, green_mask, mask_bbox


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="COM3")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()

    out_dir = args.out.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    link = DeviceLink(args.port, 115200)
    suite = Suite(link, out_dir)
    try:
        try:
            link.wait_ready(timeout=3)
        except ProtocolError:
            link.ping()
        info = suite.info("initial")
        suite.check(info["width"] == 800 and info["height"] == 480,
                    "设备启动为横屏主菜单")

        for _ in range(4):
            suite.key("D", settle=0.16)
        suite.key("O", settle=0.36)
        suite.capture("01_reveal_menu.png")
        suite.key("D", settle=0.18)
        suite.key("O", settle=0.32)
        suite.capture("02_light_ready.png")

        started = time.monotonic()
        suite.key("O", settle=0.05)
        remaining = 104.5 - (time.monotonic() - started)
        if remaining > 0:
            time.sleep(remaining)
        shot = suite.capture("03_light_stage2_chest.png")

        logical = Image.fromarray(shot.astype(np.uint8), "RGB").rotate(90, expand=True)
        logical.save(out_dir / "03_light_stage2_chest_logical.png", format="PNG")
        array = np.asarray(logical, dtype=np.int16)
        bbox = mask_bbox(array, (0, 0, 480, 800), green_mask)
        suite.check(bbox is not None, "轻第二段出现胸环靶")
        if bbox:
            width = bbox[2] - bbox[0]
            height = bbox[3] - bbox[1]
            suite.check(370 <= width <= 400 and 685 <= height <= 720 and
                        35 <= bbox[0] <= 60 and 55 <= bbox[1] <= 85,
                        "轻第二段使用 chest_target.png 并放大铺满 480×800",
                        f"逻辑可见范围={bbox}, {width}×{height}, 期望约 (48,70)-(434,773)")
        suite.log("RESULT REVEAL CHEST DEVICE PASS")
    except Exception as error:
        suite.error = f"{type(error).__name__}: {error}"
        suite.log(f"FAIL {suite.error}")
        if suite.last_array is not None:
            Image.fromarray(suite.last_array.astype(np.uint8), "RGB").save(
                out_dir / "failed_last_frame.png")
        return_code = 1
    else:
        return_code = 0
    finally:
        link.close()
        suite.write_evidence()
        print(f"EVIDENCE {out_dir / 'results.json'}", flush=True)
    return return_code


if __name__ == "__main__":
    raise SystemExit(main())
