"""串口驱动板端真实 RGB 前缓冲截图、受控输入及 P8 实机验证。"""

import argparse
import datetime as dt
import hashlib
import json
from pathlib import Path
import struct
import sys
import time
import zlib

import numpy as np
from PIL import Image
import serial


REQ_PING = 0x01
REQ_KEY = 0x02
REQ_TAP = 0x03
REQ_SCREENSHOT = 0x04
REQ_INFO = 0x05

RESP_ACK = 0x80
RESP_SHOT_HEADER = 0x81
RESP_SHOT_DATA = 0x82
RESP_SHOT_END = 0x83
RESP_INFO = 0x84
RESP_ERROR = 0x7F

KEYS = {
    "UP": 0x1001,
    "DOWN": 0x1002,
    "LEFT": 0x1003,
    "RIGHT": 0x1004,
    "O": 0x1005,
    "A": 0x1006,
    "B": 0x1007,
    "C": 0x1008,
    "D": 0x1009,
    "BACK": 0x100A,
}

WIDTH = 800
HEIGHT = 480
READY_MARKER = b"@DVREADY1"


class ProtocolError(RuntimeError):
    pass


def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF


def _rgb565_table():
    table = [b""] * 65536
    for value in range(65536):
        r = (value >> 11) & 0x1F
        g = (value >> 5) & 0x3F
        b = value & 0x1F
        table[value] = bytes(((r * 255 + 15) // 31,
                              (g * 255 + 31) // 63,
                              (b * 255 + 15) // 31))
    return table


RGB565_TABLE = _rgb565_table()


def expected_rgb565(hex_color):
    r = (hex_color >> 16) & 0xFF
    g = (hex_color >> 8) & 0xFF
    b = hex_color & 0xFF
    r5, g6, b5 = r >> 3, g >> 2, b >> 3
    return ((r5 << 3) | (r5 >> 2),
            (g6 << 2) | (g6 >> 4),
            (b5 << 3) | (b5 >> 2))


class DeviceLink:
    def __init__(self, port, baud):
        self.port = port
        self.baud = baud
        self.ser = serial.Serial()
        self.ser.port = port
        self.ser.baudrate = baud
        self.ser.timeout = 0.05
        self.ser.write_timeout = 3
        self.ser.dtr = False
        self.ser.rts = False
        self.ser.open()
        self.ser.dtr = False
        self.ser.rts = False
        self.buffer = bytearray()
        self.seq = 0

    def close(self):
        self.ser.close()

    def _next_seq(self):
        self.seq = (self.seq + 1) & 0xFF
        if self.seq == 0:
            self.seq = 1
        return self.seq

    def _read_some(self, timeout=0.05):
        old_timeout = self.ser.timeout
        self.ser.timeout = timeout
        data = self.ser.read(4096)
        self.ser.timeout = old_timeout
        if data:
            self.buffer.extend(data)
        return data

    def wait_ready(self, timeout=12):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            index = self.buffer.find(READY_MARKER)
            if index >= 0:
                end = index + len(READY_MARKER)
                if len(self.buffer) > end and self.buffer[end:end + 1] == b"\n":
                    end += 1
                elif len(self.buffer) > end and self.buffer[end:end + 2] == b"\r\n":
                    end += 2
                del self.buffer[:end]
                return
            if len(self.buffer) > 4096:
                del self.buffer[:-64]
            self._read_some(0.1)
        raise ProtocolError("未收到 @DVREADY1，确认 COM 口与测试固件")

    def read_packet(self, timeout=5.0):
        deadline = time.monotonic() + timeout
        while True:
            start = self.buffer.find(b"\xA5\x5A")
            if start >= 0:
                if start:
                    del self.buffer[:start]
                if len(self.buffer) >= 6:
                    length = self.buffer[4] | (self.buffer[5] << 8)
                    total = 2 + 4 + length + 4
                    if length > 2048:
                        del self.buffer[:1]
                        continue
                    if len(self.buffer) >= total:
                        packet = bytes(self.buffer[:total])
                        del self.buffer[:total]
                        expected = struct.unpack_from("<I", packet, total - 4)[0]
                        actual = crc32(packet[2:total - 4])
                        if expected != actual:
                            raise ProtocolError("响应包 CRC 校验失败")
                        packet_type = packet[2]
                        seq = packet[3]
                        payload = packet[6:6 + length]
                        return packet_type, seq, payload
            elif self.buffer:
                keep = 1 if self.buffer[-1:] == b"\xA5" else 0
                if keep:
                    del self.buffer[:-keep]
                else:
                    self.buffer.clear()

            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise ProtocolError("等待设备响应超时")
            self._read_some(min(0.05, remaining))

    def send_request(self, request_type, payload=b""):
        if len(payload) > 64:
            raise ValueError("请求负载过长")
        seq = self._next_seq()
        header = struct.pack("<BBH", request_type, seq, len(payload))
        body = header + payload
        packet = b"\x5A\xA5" + body + struct.pack("<I", crc32(body))
        self.ser.write(packet)
        self.ser.flush()
        return seq

    def _raise_if_error(self, packet_type, payload):
        if packet_type == RESP_ERROR:
            raise ProtocolError(payload.decode("utf-8", errors="replace"))

    def ping(self):
        seq = self.send_request(REQ_PING)
        while True:
            packet_type, rseq, payload = self.read_packet()
            self._raise_if_error(packet_type, payload)
            if packet_type == RESP_ACK and rseq == seq:
                status, request_type, echoed, _ = struct.unpack("<BBBB", payload)
                if status != 0 or request_type != REQ_PING or echoed != seq:
                    raise ProtocolError(f"PING 失败 status={status}")
                return

    def key(self, name, confirm_edge=None):
        key_code = KEYS[name]
        if confirm_edge is None:
            confirm_edge = name == "O"
        payload = struct.pack("<IB", key_code, 1 if confirm_edge else 0)
        seq = self.send_request(REQ_KEY, payload)
        while True:
            packet_type, rseq, data = self.read_packet()
            self._raise_if_error(packet_type, data)
            if packet_type == RESP_ACK and rseq == seq:
                status, request_type, echoed, _ = struct.unpack("<BBBB", data)
                if status != 0 or request_type != REQ_KEY or echoed != seq:
                    raise ProtocolError(f"KEY {name} 失败 status={status}")
                return

    def tap(self, x, y, duration_ms=120):
        if not (0 <= x < WIDTH and 0 <= y < HEIGHT):
            raise ValueError("触摸坐标越界")
        payload = struct.pack("<hhH", x, y, duration_ms)
        seq = self.send_request(REQ_TAP, payload)
        while True:
            packet_type, rseq, data = self.read_packet()
            self._raise_if_error(packet_type, data)
            if packet_type == RESP_ACK and rseq == seq:
                status, request_type, echoed, _ = struct.unpack("<BBBB", data)
                if status != 0 or request_type != REQ_TAP or echoed != seq:
                    raise ProtocolError(f"TAP({x},{y}) 失败 status={status}")
                return

    def info(self):
        seq = self.send_request(REQ_INFO)
        while True:
            packet_type, rseq, payload = self.read_packet()
            self._raise_if_error(packet_type, payload)
            if packet_type == RESP_INFO and rseq == seq:
                return json.loads(payload.decode("utf-8"))

    def screenshot(self):
        seq = self.send_request(REQ_SCREENSHOT)
        header = None
        compressed = bytearray()
        end = None
        while end is None:
            packet_type, rseq, payload = self.read_packet(timeout=15.0)
            self._raise_if_error(packet_type, payload)
            if rseq != seq:
                continue
            if packet_type == RESP_SHOT_HEADER and header is None:
                header = struct.unpack("<HHBBHIIIII", payload)
            elif packet_type == RESP_SHOT_DATA:
                compressed.extend(payload)
            elif packet_type == RESP_SHOT_END:
                end = struct.unpack("<III", payload)
        if header is None:
            raise ProtocolError("截图缺少头信息")

        width, height, pixel_format, encoding, _, frame_seq, raw_size, data_size, raw_crc, data_crc = header
        if (width, height, pixel_format, encoding) != (WIDTH, HEIGHT, 1, 1):
            raise ProtocolError(f"截图格式不支持: {header}")
        if len(compressed) != data_size:
            raise ProtocolError(f"压缩长度不符 {len(compressed)} != {data_size}")
        if crc32(compressed) != data_crc:
            raise ProtocolError("压缩数据 CRC 不符")
        if end != (frame_seq, raw_crc, data_crc):
            raise ProtocolError("截图结束校验不符")

        raw = bytearray()
        pos = 0
        while pos < len(compressed):
            if pos + 2 > len(compressed):
                raise ProtocolError("RLE token 截断")
            token = struct.unpack_from("<H", compressed, pos)[0]
            pos += 2
            if token & 0x8000:
                count = token & 0x7FFF
                nbytes = count * 2
                if count == 0 or pos + nbytes > len(compressed):
                    raise ProtocolError("RLE literal 无效")
                raw.extend(compressed[pos:pos + nbytes])
                pos += nbytes
            else:
                count = token
                if count == 0 or pos + 2 > len(compressed):
                    raise ProtocolError("RLE repeat 无效")
                raw.extend(compressed[pos:pos + 2] * count)
                pos += 2
            if len(raw) > raw_size:
                raise ProtocolError("RLE 输出超出原始大小")
        if len(raw) != raw_size or raw_size != WIDTH * HEIGHT * 2:
            raise ProtocolError("原始帧大小不符")
        if crc32(raw) != raw_crc:
            raise ProtocolError("原始 RGB565 帧 CRC 不符")

        values = struct.unpack(f"<{WIDTH * HEIGHT}H", raw)
        rgb = b"".join(RGB565_TABLE[value] for value in values)
        image = Image.frombytes("RGB", (WIDTH, HEIGHT), rgb)
        meta = {
            "width": width,
            "height": height,
            "pixel_format": "RGB565LE",
            "encoding": "RLE16",
            "frame_seq": frame_seq,
            "raw_size": raw_size,
            "data_size": data_size,
            "raw_crc32": f"{raw_crc:08x}",
            "data_crc32": f"{data_crc:08x}",
        }
        return image, meta


def region(array, box):
    x1, y1, x2, y2 = box
    return array[y1:y2, x1:x2]


def rgb_distance(pixel, expected):
    return int(np.max(np.abs(np.asarray(pixel, dtype=np.int16) -
                             np.asarray(expected, dtype=np.int16))))


def count_diff(array, box, background, threshold=24):
    sub = region(array, box).astype(np.int16)
    delta = np.max(np.abs(sub - np.asarray(background, dtype=np.int16)), axis=2)
    return int(np.count_nonzero(delta > threshold))


def mask_bbox(array, box, predicate):
    sub = region(array, box).astype(np.int16)
    mask = predicate(sub)
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        return None
    x1, y1, _, _ = box
    return (x1 + int(xs.min()), y1 + int(ys.min()),
            x1 + int(xs.max()) + 1, y1 + int(ys.max()) + 1)


def green_mask(sub):
    return (sub[:, :, 1] > sub[:, :, 0] + 30) & (sub[:, :, 1] > sub[:, :, 2] + 15)


def blue_mask(sub):
    return (sub[:, :, 2] > sub[:, :, 0] + 20) & (sub[:, :, 2] > sub[:, :, 1] + 10)


def black_mask(sub):
    return np.max(sub, axis=2) < 40


class Suite:
    def __init__(self, link, out_dir):
        self.link = link
        self.out_dir = out_dir
        self.shot_dir = out_dir / "screenshots"
        self.shot_dir.mkdir(parents=True, exist_ok=True)
        self.logs = []
        self.screenshots = []
        self.checks = []
        self.info_trace = []
        self.last_array = None
        self.last_name = None
        self.started = dt.datetime.now().astimezone().isoformat(timespec="seconds")
        self.error = None

    def log(self, text):
        line = f"[{dt.datetime.now().strftime('%H:%M:%S')}] {text}"
        print(line, flush=True)
        self.logs.append(line)

    def check(self, condition, name, detail=""):
        if not condition:
            raise AssertionError(f"{name}: {detail}")
        self.checks.append({"name": name, "detail": detail})
        self.log(f"PASS {name}" + (f" - {detail}" if detail else ""))

    def key(self, name, settle=0.14, confirm_edge=None):
        self.log(f"KEY {name}")
        self.link.key(name, confirm_edge=confirm_edge)
        time.sleep(settle)

    def tap(self, x, y, duration=120, settle=0.24):
        self.log(f"TAP ({x},{y}) {duration}ms")
        self.link.tap(x, y, duration)
        time.sleep(settle)

    def info(self, label):
        data = self.link.info()
        self.info_trace.append({"label": label, **data})
        self.log(f"INFO {label}: free int={data['internal_free']} psram={data['psram_free']} "
                 f"fps={data['fps']} seq={data['frame_seq']}")
        return data

    def capture(self, name):
        image, meta = self.link.screenshot()
        path = self.shot_dir / name
        image.save(path, format="PNG")
        array = np.asarray(image, dtype=np.int16)
        self.last_array = array
        self.last_name = name
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        entry = {"file": f"screenshots/{name}", "sha256": digest, **meta}
        self.screenshots.append(entry)
        self.log(f"SHOT {name}: seq={meta['frame_seq']} raw={meta['raw_size']} "
                 f"rle={meta['data_size']} crc={meta['raw_crc32']}")
        return array

    def write_evidence(self):
        results = {
            "run_id": self.out_dir.name,
            "started": self.started,
            "finished": dt.datetime.now().astimezone().isoformat(timespec="seconds"),
            "port": self.link.port,
            "baud": self.link.baud,
            "firmware": "P9DV1",
            "status": "通过" if self.error is None else "失败",
            "error": self.error,
            "checks": self.checks,
            "screenshots": self.screenshots,
            "device_info": self.info_trace,
        }
        (self.out_dir / "results.json").write_text(
            json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
        (self.out_dir / "run.log").write_text("\n".join(self.logs) + "\n", encoding="utf-8")

    def enter_points_and_save(self, points):
        for index, (x, y) in enumerate(points, start=1):
            self.tap(x, y, 120, 0.26)
            self.key("O", settle=0.26)
            self.log(f"已保存校准点 {index}: ({x},{y})")

    def run(self):
        link = self.link
        link.ping()
        info0 = self.info("initial")
        self.check(info0["width"] == WIDTH and info0["height"] == HEIGHT,
                   "设备报告 800×480", str(info0))
        self.check(info0["frame_seq"] > 0, "已收到真实显示帧", f"frame_seq={info0['frame_seq']}")

        dark_menu = expected_rgb565(0x151A1F)
        main = self.capture("01_main_menu.png")
        self.check(rgb_distance(main[5, 5], dark_menu) <= 4,
                   "主菜单深色背景", f"pixel={tuple(int(v) for v in main[5, 5])}")
        self.check(rgb_distance(main[120, 700], expected_rgb565(0x2D5F83)) <= 8,
                   "主菜单首行选中态", f"pixel={tuple(int(v) for v in main[120, 700])}")

        self.key("O", settle=0.42)
        aim_initial = self.capture("02_aim_initial.png")
        white = expected_rgb565(0xFFFFFF)
        self.check(rgb_distance(aim_initial[5, 5], white) <= 2, "联动瞄准白底")
        self.check(count_diff(aim_initial, (120, 60, 600, 410), white, 28) > 800,
                   "联动瞄准两圈与准星已渲染",
                   f"ink={count_diff(aim_initial, (120, 60, 600, 410), white, 28)}")

        self.key("O", settle=0.52)
        aim_linked = self.capture("03_aim_linked.png")
        self.check(rgb_distance(aim_linked[5, 5], white) <= 2, "联动标靶白底")
        green_bbox = mask_bbox(aim_linked, (0, 0, 550, 446), green_mask)
        self.check(green_bbox is not None, "联动胸环靶可见")
        if green_bbox:
            gx1, gy1, gx2, gy2 = green_bbox
            gw, gh = gx2 - gx1, gy2 - gy1
            self.check(345 <= gw <= 380 and 385 <= gh <= 420,
                       "联动胸环靶按 1.5 倍放大",
                       f"可见绿色范围={green_bbox}, {gw}×{gh}, 原始 241×267 -> 约 362×401")
            self.check(45 <= gx1 <= 90 and gx2 <= 455 and gy1 >= 20 and gy2 <= 455,
                       "联动胸环靶完整位于屏内", f"bbox={green_bbox}")

        self.key("BACK", settle=0.30)
        self.key("D", settle=0.16)
        self.key("O", settle=0.36)
        circle_collect = self.capture("04_circle_collect.png")
        self.check(rgb_distance(circle_collect[5, 5], white) <= 2, "圆靶采集白底")
        circle_bbox = mask_bbox(circle_collect, (340, 180, 460, 300), black_mask)
        self.check(circle_bbox is not None, "圆靶黑圆存在")
        if circle_bbox:
            cw, ch = circle_bbox[2] - circle_bbox[0], circle_bbox[3] - circle_bbox[1]
            self.check(76 <= cw <= 80 and 76 <= ch <= 80,
                       "圆靶直径 78 px", f"bbox={circle_bbox}, {cw}×{ch}")

        excellent = [(400, 260), (390, 240), (400, 240), (390, 250)]
        self.enter_points_and_save(excellent)
        circle_points = self.capture("05_circle_points.png")
        self.check(rgb_distance(circle_points[5, 5], white) <= 2, "圆靶回看白底")
        for index, (x, y) in enumerate(excellent, start=1):
            blue = int(np.count_nonzero(
                blue_mask(region(circle_points, (x - 12, y - 12, x + 13, y + 13)))))
            self.check(blue >= 20, f"圆靶点位 {index} 蓝白标记", f"blue_pixels={blue}")
        self.key("O", settle=0.34)
        excellent_img = self.capture("06_circle_excellent_result.png")
        self.check(rgb_distance(excellent_img[5, 5], white) <= 2, "圆靶优秀结果白底")
        self.check(count_diff(excellent_img, (40, 80, 790, 170), white, 35) > 500,
                   "圆靶 48 px 等级主行已渲染",
                   f"ink={count_diff(excellent_img, (40, 80, 790, 170), white, 35)}")
        self.check(count_diff(excellent_img, (50, 185, 760, 390), white, 35) > 500,
                   "圆靶四点误差明细已渲染")

        self.key("O", settle=0.36)
        circle_reset = self.capture("07_circle_reset.png")
        reset_bbox = mask_bbox(circle_reset, (340, 180, 460, 300), black_mask)
        self.check(rgb_distance(circle_reset[5, 5], white) <= 2 and reset_bbox is not None,
                   "圆靶 O 重置返回白底采集")
        if reset_bbox:
            rw, rh = reset_bbox[2] - reset_bbox[0], reset_bbox[3] - reset_bbox[1]
            self.check(76 <= rw <= 80 and 76 <= rh <= 80,
                       "重置后圆靶仍为 78 px", f"bbox={reset_bbox}")

        circle_pass = [(390, 240), (410, 240), (400, 220), (400, 260)]
        self.enter_points_and_save(circle_pass)
        self.key("O", settle=0.34)
        pass_img = self.capture("08_circle_pass_result.png")
        self.check(rgb_distance(pass_img[5, 5], white) <= 2 and
                   count_diff(pass_img, (40, 80, 790, 170), white, 35) > 500,
                   "圆靶不及格以外边界：及格结果页")
        self.key("O", settle=0.28)
        self.key("BACK", settle=0.30)

        self.key("D", settle=0.16)
        self.key("O", settle=0.36)
        self.tap(400, 240, 120, 0.28)
        chest_collect = self.capture("09_chest_collect.png")
        chest_dark = expected_rgb565(0x161C26)
        self.check(rgb_distance(chest_collect[5, 5], chest_dark) <= 6, "胸环靶采集原深色背景")
        chest_green_bbox = mask_bbox(chest_collect, (220, 60, 590, 430), green_mask)
        self.check(chest_green_bbox is not None, "胸环靶图像存在")
        if chest_green_bbox:
            cgw, cgh = chest_green_bbox[2] - chest_green_bbox[0], chest_green_bbox[3] - chest_green_bbox[1]
            self.check(225 <= cgw <= 255 and 250 <= cgh <= 280,
                       "胸环靶采集保持 300×300 未放大",
                       f"bbox={chest_green_bbox}, 可见范围 {cgw}×{cgh}")

        chest_good = [(400, 220), (390, 240), (408, 240), (390, 252)]
        self.enter_points_and_save(chest_good)
        chest_points = self.capture("10_chest_points.png")
        self.check(rgb_distance(chest_points[5, 5], chest_dark) <= 6 and
                   count_diff(chest_points, (40, 20, 760, 440), chest_dark, 40) > 500,
                   "胸环靶保存点回看")
        self.key("O", settle=0.34)
        good_img = self.capture("11_chest_good_result.png")
        result_dark = expected_rgb565(0x111820)
        self.check(rgb_distance(good_img[5, 5], result_dark) <= 6, "胸环靶结果深色背景")
        self.check(count_diff(good_img, (40, 80, 790, 170), result_dark, 40) > 500,
                   "胸环靶良好 48 px 主行已渲染",
                   f"ink={count_diff(good_img, (40, 80, 790, 170), result_dark, 40)}")
        self.check(count_diff(good_img, (50, 185, 760, 390), result_dark, 40) > 500,
                   "胸环靶误差明细已渲染")
        self.key("O", settle=0.34)
        chest_reset = self.capture("12_chest_reset.png")
        self.check(rgb_distance(chest_reset[5, 5], chest_dark) <= 6 and
                   mask_bbox(chest_reset, (0, 0, 800, 445), green_mask) is not None,
                   "胸环靶 O 重置返回采集")

        chest_fail = [(405, 250), (390, 240), (430, 240), (410, 210)]
        self.enter_points_and_save(chest_fail)
        self.key("O", settle=0.34)
        fail_img = self.capture("13_chest_fail_result.png")
        self.check(rgb_distance(fail_img[5, 5], result_dark) <= 6 and
                   count_diff(fail_img, (40, 80, 790, 170), result_dark, 40) > 500,
                   "胸环靶不及格结果页已渲染")
        self.key("O", settle=0.28)
        self.key("BACK", settle=0.30)

        self.key("D", settle=0.14)
        self.key("O", settle=0.34)
        motion_menu = self.capture("14_motion_menu.png")
        self.check(rgb_distance(motion_menu[5, 5], dark_menu) <= 4 and
                   count_diff(motion_menu, (30, 20, 760, 440), dark_menu, 40) > 800,
                   "运动目标入口保留")
        self.key("O", settle=0.36)
        motion_ready = self.capture("15_motion_ready.png")
        self.check(count_diff(motion_ready, (30, 20, 760, 440), dark_menu, 40) > 500,
                   "运动训练准备页保留")
        self.key("O", settle=0.38)
        motion_run = self.capture("16_motion_running.png")
        self.check(count_diff(motion_run, (30, 20, 760, 440), dark_menu, 40) > 500,
                   "运动训练运行页保留")
        self.key("O", settle=0.28)
        motion_pause = self.capture("17_motion_paused.png")
        self.check(count_diff(motion_pause, (30, 20, 760, 440), dark_menu, 40) > 500,
                   "运动训练暂停帧保留")
        self.key("O", settle=0.20)
        self.key("BACK", settle=0.24)
        self.key("BACK", settle=0.30)

        self.key("D", settle=0.14)
        self.key("O", settle=0.34)
        reveal_menu = self.capture("18_reveal_menu.png")
        self.check(rgb_distance(reveal_menu[5, 5], dark_menu) <= 4 and
                   count_diff(reveal_menu, (30, 20, 760, 440), dark_menu, 40) > 800,
                   "隐显目标入口保留")
        highlight_bbox = mask_bbox(reveal_menu, (460, 20, 620, 460), blue_mask)
        self.check(highlight_bbox is not None and
                   85 <= highlight_bbox[2] - highlight_bbox[0] <= 105 and
                   350 <= highlight_bbox[3] - highlight_bbox[1] <= 400 and
                   490 <= highlight_bbox[0] <= 500 and 45 <= highlight_bbox[1] <= 55,
                   "隐显菜单为 480×800 顺时针旋转 90°",
                   f"highlight={highlight_bbox}, 期望约 95×380 位于 x≈494,y≈50")
        # 逻辑坐标 (240,258) 顺时针映射到物理 (541,240)，直接验证触摸旋转映射。
        self.tap(541, 240, 120, 0.34)
        reveal_ready = self.capture("19_reveal_ready.png")
        self.check(count_diff(reveal_ready, (30, 20, 760, 440), dark_menu, 40) > 500,
                   "隐显步模式准备页保留",
                   "由旋转后的物理触摸命中“步”菜单")
        self.key("O", settle=0.42)
        reveal_countdown = self.capture("20_reveal_countdown.png")
        self.check(count_diff(reveal_countdown, (80, 40, 720, 440), dark_menu, 40) > 1500,
                   "隐显步模式大字号倒计时保留",
                   f"ink={count_diff(reveal_countdown, (80, 40, 720, 440), dark_menu, 40)}")
        # 逻辑右上角返回区中心 (400,32) 映射到物理 (767,400)。
        self.tap(767, 400, 120, 0.32)
        reveal_menu_back = self.capture("20b_reveal_menu_after_touch.png")
        self.check(rgb_distance(reveal_menu_back[240, 541],
                                expected_rgb565(0x2D5F83)) <= 8,
                   "旋转后的返回热区触摸有效")
        self.key("BACK", settle=0.30)
        main_restored = self.capture("21_main_after_reveal.png")
        self.check(rgb_distance(main_restored[5, 5], dark_menu) <= 4 and
                   rgb_distance(main_restored[400, 700],
                                expected_rgb565(0x2D5F83)) <= 8 and
                   rgb_distance(main_restored[120, 700],
                                expected_rgb565(0x232A31)) <= 8,
                   "退出功能5恢复 800×480 横屏主菜单")

        self.info("after_suite")
        for _ in range(2):
            self.tap(200, 120, 100, 0.22)
            self.key("BACK", settle=0.22)
        before = self.info("memory_before_10_cycles")
        for _ in range(10):
            self.tap(200, 120, 90, 0.20)
            self.key("BACK", settle=0.20)
        after = self.info("memory_after_10_cycles")
        internal_delta = after["internal_free"] - before["internal_free"]
        psram_delta = after["psram_free"] - before["psram_free"]
        self.check(after["frame_seq"] > info0["frame_seq"], "真实显示帧持续刷新",
                   f"{info0['frame_seq']} -> {after['frame_seq']}")
        self.check(internal_delta >= -32768 and psram_delta >= -32768,
                   "空格返回 10 轮后内部 RAM/PSRAM 稳定",
                   f"INTERNAL Δ={internal_delta:+d}, PSRAM Δ={psram_delta:+d}, "
                   f"largest INTERNAL={after['internal_largest']}, PSRAM={after['psram_largest']}")
        self.check(after["internal_free"] >= 512 and after["internal_largest"] >= 256 and
                   after["psram_largest"] > 500000,
                   "仍保留基础连续内存块",
                   f"INTERNAL free={after['internal_free']}, "
                   f"largest={after['internal_largest']}, "
                   f"PSRAM largest={after['psram_largest']}")
        self.log("RESULT P9 DEVICE VERIFY PASS")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="COM3")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args()
    stamp = dt.datetime.now().strftime("p9-device-%Y%m%d-%H%M%S")
    out_dir = (args.out or (Path(__file__).resolve().parent.parent / "pc_sim" / "out" / stamp)).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    link = DeviceLink(args.port, args.baud)
    suite = Suite(link, out_dir)
    try:
        suite.log(f"open {args.port} @ {args.baud}, output={out_dir}")
        try:
            link.wait_ready(timeout=3)
            suite.log("device ready")
        except ProtocolError:
            link.ping()
            suite.log("device active; resumed existing verify session")
        suite.run()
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
    sys.exit(main())
