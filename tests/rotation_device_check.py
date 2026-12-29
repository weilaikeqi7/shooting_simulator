"""Check the first presented frame after each hardware orientation change."""

import argparse
import json
from pathlib import Path
import time

from device_verify import DeviceLink, ProtocolError, expected_rgb565, rgb_distance


def wait_frame(link, previous):
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        info = link.info()
        if info["frame_seq"] > previous:
            return info
    raise RuntimeError("No new frame after navigation")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="COM3")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    records = []
    references = {}
    link = DeviceLink(args.port, 115200)

    def capture(name, previous, portrait, selected):
        info = wait_frame(link, previous)
        image, meta = link.screenshot()
        if portrait:
            image = image.rotate(90, expand=True)
            sample = (408, 258 + selected * 140)
        else:
            sample = (700, 400)
        image.save(args.out / f"{name}.png")
        assert rgb_distance(image.getpixel((5, 5)), expected_rgb565(0x151A1F)) <= 4
        assert rgb_distance(image.getpixel(sample), expected_rgb565(0x2D5F83)) <= 8
        assert meta["frame_seq"] == previous + 1, (name, previous, meta)
        reference_key = (portrait, selected)
        crc = meta["raw_crc32"]
        assert references.setdefault(reference_key, crc) == crc, (name, crc)
        record = {"name": name, "previous": previous, **meta, "render_ms": info["render_ms"]}
        records.append(record)
        print(name, "PASS", crc, flush=True)
        return meta["frame_seq"]

    try:
        try:
            link.wait_ready(timeout=3)
        except ProtocolError:
            link.ping()
        for _ in range(4):
            previous = link.info()["frame_seq"]
            link.key("D")
            wait_frame(link, previous)

        selected = 0
        for cycle in range(6):
            previous = link.info()["frame_seq"]
            if cycle % 2:
                link.key("D")
                previous = wait_frame(link, previous)["frame_seq"]
                link.tap(400, 405)
            else:
                link.key("O")
            previous = capture(f"{cycle}_portrait", previous, True, selected)
            if cycle % 2:
                link.key("D")
                previous = wait_frame(link, previous)["frame_seq"]
                selected = (selected + 1) % 3
            link.key("BACK")
            capture(f"{cycle}_landscape", previous, False, 4)
    finally:
        link.close()
        (args.out / "results.json").write_text(json.dumps(records, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
