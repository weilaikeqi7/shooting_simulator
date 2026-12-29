"""Create the deterministic P8 firmware archive and its SHA-256 manifest."""

import argparse
import hashlib
from pathlib import Path
import zipfile


ROOT = Path(__file__).resolve().parents[1]
ARCHIVE_NAME = "shooting_simulator_v2_P8_firmware.zip"
IMAGES = (
    ("bootloader/bootloader.bin", "bootloader/bootloader.bin"),
    ("partition_table/partition-table.bin", "partition_table/partition-table.bin"),
    ("shooting_simulator.bin", "shooting_simulator.bin"),
    ("mmap_build/mmap_assets/assets/assets.bin",
     "mmap_build/mmap_assets/assets/assets.bin"),
)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, default=ROOT / "build/p8_verify")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    build = args.build.resolve()
    output = (args.output or build / ARCHIVE_NAME).resolve()
    files = [("flash_args", build / "flash_args")]
    files.extend((name, build / source) for name, source in IMAGES)
    missing = [str(path) for _, path in files if not path.is_file()]
    if missing:
        raise RuntimeError("Missing firmware build outputs: " + ", ".join(missing))

    sums = "".join(f"{digest(path.read_bytes())}  {name}\n" for name, path in files)
    sums_path = build / "SHA256SUMS.txt"
    sums_path.write_bytes(sums.encode("ascii"))
    files.append(("SHA256SUMS.txt", sums_path))

    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED,
                         compresslevel=9) as archive:
        for name, path in files:
            info = zipfile.ZipInfo(name, (2026, 12, 29, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, path.read_bytes(), compresslevel=9)

    with zipfile.ZipFile(output) as archive:
        bad = archive.testzip()
        if bad:
            raise RuntimeError(f"Corrupt archive member: {bad}")
        for name, path in files:
            if archive.read(name) != path.read_bytes():
                raise RuntimeError(f"Archive differs from build output: {name}")
    print(f"PASS: {output.name} ({output.stat().st_size:,} bytes)")
    print(f"SHA256 {digest(output.read_bytes())}  {output.name}")
    for name, path in files:
        print(f"{digest(path.read_bytes())}  {name}")


if __name__ == "__main__":
    main()
