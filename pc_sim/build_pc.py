"""Build the real LVGL 9.5.0 application with the isolated x64 C compiler."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import json
import ctypes
import hashlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BUILD = HERE / "build"
LVGL = ROOT / "managed_components/lvgl__lvgl"
FT = ROOT / "managed_components/espressif__freetype/freetype"
TCC = HERE / "tools/tcc/tccbox/tcc_dist/tcc.exe"
FT_DLLS = Path(os.environ.get("PC_SIM_FREETYPE_DIR",
    str(Path.home() / ".cache/codex-runtimes/codex-primary-runtime/dependencies/native/poppler/Library/bin")))


def run(args):
    subprocess.run([str(a) for a in args], check=True, cwd=HERE)


def main():
    BUILD.mkdir(exist_ok=True)
    if not TCC.is_file():
        raise RuntimeError("TinyCC missing; run setup.ps1")
    if not (LVGL / "lvgl.h").is_file():
        raise RuntimeError("Missing repository LVGL 9.5.0")
    if not (FT / "include/ft2build.h").is_file():
        raise RuntimeError("Missing FreeType headers")
    for name in ("freetype.dll", "libpng16.dll", "zlib.dll", "vcruntime140.dll"):
        src = FT_DLLS / name
        if not src.is_file():
            raise RuntimeError(f"Missing local FreeType runtime dependency {src}")
        dst = BUILD / name
        if not dst.exists() or dst.stat().st_mtime_ns != src.stat().st_mtime_ns:
            shutil.copy2(src, dst)
    export = BUILD / "freetype.def"
    if not export.exists() or export.stat().st_mtime_ns < (BUILD / "freetype.dll").stat().st_mtime_ns:
        run([TCC, "-impdef", BUILD / "freetype.dll", "-o", export])

    app = [ROOT / "main" / name for name in (
        "shooting_app.c", "calibration_score.c", "motion_flow.c", "motion_score.c", "motion_view.c",
        "reveal_flow.c", "reveal_view.c")]
    pc = [HERE / name for name in ("simulator.c", "assets_pc.c", "ui_tests.c")]
    lv = sorted((LVGL / "src").rglob("*.c"))
    sources = app + pc + lv
    headers = (list((LVGL / "src").rglob("*.h")) + list((FT / "include").rglob("*.h"))
               + list((ROOT / "main").glob("*.h")) + list(HERE.glob("*.h"))
               + list((HERE / "compat").glob("*.h")))
    inputs = sources + headers + [LVGL / "lvgl.h", export, Path(__file__)]
    exe = BUILD / "shooting_simulator_pc.exe"
    if not exe.exists() or any(p.stat().st_mtime_ns > exe.stat().st_mtime_ns for p in inputs):
        args = ["-std=c11", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_LVGL_H_INCLUDE_SIMPLE",
                "-DLV_KCONFIG_IGNORE", "-D_WIN32_WINNT=0x0601",
                "-I" + str(HERE), "-I" + str(HERE / "compat"),
                "-I" + str(ROOT / "main"), "-I" + str(LVGL),
                "-I" + str(FT / "include")]
        args += [str(p) for p in sources] + [str(export), "-luser32", "-lgdi32", "-lkernel32",
                                                   "-o", str(exe)]
        rsp = BUILD / "build.rsp"
        rsp.write_text("\n".join('"' + s.replace("\\", "/") + '"' for s in args),
                       encoding="utf-8")
        print(f"Compiling {len(sources)} C files with native x64 TinyCC", flush=True)
        run([TCC, "@" + str(rsp)])
    else:
        print("Windows executable is up to date.", flush=True)
    native_tests = (
        ("reveal_flow_test.exe", ["reveal_flow.c"], "reveal_flow_test.c"),
        ("motion_flow_test.exe", ["motion_flow.c", "motion_score.c"], "motion_flow_test.c"),
        ("calibration_score_test.exe", ["calibration_score.c"], "calibration_score_test.c"),
    )
    for executable, modules, test_name in native_tests:
        out = BUILD / executable
        test = ROOT / "tests" / test_name
        paths = [ROOT / "main" / m for m in modules] + [test]
        if not out.exists() or any(p.stat().st_mtime_ns > out.stat().st_mtime_ns for p in paths + headers):
            run([TCC, "-std=c11", "-I" + str(ROOT / "main"), *paths, "-o", out])
    version = subprocess.check_output([str(TCC), "-v"], stderr=subprocess.STDOUT).decode(errors="replace").strip()
    with os.add_dll_directory(str(BUILD)):
        library = ctypes.CDLL(str(BUILD / "freetype.dll"))
        face = ctypes.c_void_p()
        if library.FT_Init_FreeType(ctypes.byref(face)) != 0:
            raise RuntimeError("Local FreeType DLL initialization failed")
        major, minor, patch = ctypes.c_int(), ctypes.c_int(), ctypes.c_int()
        library.FT_Library_Version(face, ctypes.byref(major), ctypes.byref(minor), ctypes.byref(patch))
        library.FT_Done_FreeType(face)
    ft_version = f"{major.value}.{minor.value}.{patch.value}"
    (BUILD / "versions.json").write_text(json.dumps({"compiler": version, "lvgl": "9.5.0",
         "freetype": ft_version, "freetype_source": str(FT_DLLS),
         "freetype_sha256": hashlib.sha256((BUILD / "freetype.dll").read_bytes()).hexdigest(),
         "backend": "Win32 GDI + LVGL framebuffer + LodePNG"},
         ensure_ascii=False, indent=2), encoding="utf-8")


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"Build failure: {error}", file=sys.stderr)
        raise
