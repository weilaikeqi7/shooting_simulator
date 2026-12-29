"""Measure the real board's chest-target position trace under a controlled held joystick."""

import argparse
import json
from pathlib import Path
import struct
import time

from device_verify import DeviceLink, KEYS, REQ_KEY, RESP_ACK, ProtocolError


REQ_HOLD = 0x06
REQ_TRACE = 0x07
RESP_TRACE = 0x85


def acknowledge(link, seq, request_type):
    while True:
        packet_type, response_seq, payload = link.read_packet()
        link._raise_if_error(packet_type, payload)
        if packet_type != RESP_ACK or response_seq != seq:
            continue
        status, echoed_type, echoed_seq, _ = struct.unpack("<BBBB", payload)
        if status != 0 or echoed_type != request_type or echoed_seq != seq:
            raise ProtocolError(f"request 0x{request_type:02x} failed: status={status}")
        return


def trace(link):
    seq = link.send_request(REQ_TRACE)
    while True:
        packet_type, response_seq, payload = link.read_packet()
        link._raise_if_error(packet_type, payload)
        if packet_type != RESP_TRACE or response_seq != seq:
            continue
        count = struct.unpack_from("<H", payload)[0]
        samples = []
        offset = 2
        for _ in range(count):
            tick_ms, x, y, center_x, center_y = struct.unpack_from("<Ihhhh", payload, offset)
            offset += 12
            samples.append({
                "tick_ms": tick_ms,
                "x": x,
                "y": y,
                "center_x": center_x,
                "center_y": center_y,
            })
        return samples


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="COM3")
    parser.add_argument("--direction", choices=("UP", "DOWN", "LEFT", "RIGHT"), default="RIGHT")
    parser.add_argument("--duration", type=int, default=500)
    parser.add_argument("--menu-y", type=int, default=267)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    link = DeviceLink(args.port, 115200)
    try:
        try:
            link.wait_ready(timeout=2)
        except ProtocolError:
            link.buffer.clear()
        link.ping()
        link.tap(400, args.menu_y, duration_ms=120)
        time.sleep(1.0)

        seq = link.send_request(REQ_HOLD, struct.pack("<IH", KEYS[args.direction], args.duration))
        acknowledge(link, seq, REQ_HOLD)
        time.sleep((args.duration + 320) / 1000)
        samples = trace(link)
        info = link.info()
    finally:
        link.close()

    steps = []
    for previous, current in zip(samples, samples[1:]):
        steps.append({
            "dt_ms": (current["tick_ms"] - previous["tick_ms"]) & 0xFFFFFFFF,
            "dx": current["center_x"] - previous["center_x"],
            "dy": current["center_y"] - previous["center_y"],
        })
    result = {
        "direction": args.direction,
        "duration_ms": args.duration,
        "sample_count": len(samples),
        "samples": samples,
        "steps": steps,
        "max_step_px": max((max(abs(s["dx"]), abs(s["dy"])) for s in steps), default=0),
        "min_nonzero_step_px": min((max(abs(s["dx"]), abs(s["dy"])) for s in steps
                                    if s["dx"] or s["dy"]), default=0),
        "info": info,
    }
    (args.out / "result.json").write_text(json.dumps(result, ensure_ascii=False, indent=2),
                                           encoding="utf-8")
    print(json.dumps({key: result[key] for key in
                      ("sample_count", "max_step_px", "min_nonzero_step_px")}, ensure_ascii=False))


if __name__ == "__main__":
    main()
