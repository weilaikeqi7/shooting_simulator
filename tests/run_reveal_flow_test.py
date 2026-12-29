"""Run the C timing tests using the existing ESP RISC-V compiler and Unicorn.

Requires pyelftools and unicorn in the host Python environment. Neither is a
firmware dependency. All compiled test artifacts live in a temporary directory.
"""

import argparse
from pathlib import Path
import subprocess
import tempfile

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32
from unicorn.riscv_const import (
    UC_RISCV_REG_A0,
    UC_RISCV_REG_PC,
    UC_RISCV_REG_RA,
    UC_RISCV_REG_SP,
)


def run_test(elf_path, test_name):
    with elf_path.open("rb") as file:
        elf = ELFFile(file)
        cpu = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
        cpu.mem_map(0x1000, 0x400000)
        for segment in elf.iter_segments():
            if segment["p_type"] == "PT_LOAD":
                cpu.mem_write(segment["p_vaddr"], segment.data())
        entry = elf.header["e_entry"]
        stop = 0x300000
        cpu.reg_write(UC_RISCV_REG_SP, 0x400000)
        cpu.reg_write(UC_RISCV_REG_RA, stop)
        cpu.emu_start(entry, stop, timeout=20_000_000, count=100_000_000)
        if cpu.reg_read(UC_RISCV_REG_PC) != stop:
            raise RuntimeError("Timing tests did not return")
        result = cpu.reg_read(UC_RISCV_REG_A0)
        if result:
            raise RuntimeError(f"Timing test failed at {test_name}:{result}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cc", default="riscv32-esp-elf-gcc")
    parser.add_argument("--suite", choices=("reveal", "motion", "all"), default="reveal")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    suites = ("reveal", "motion") if args.suite == "all" else (args.suite,)
    with tempfile.TemporaryDirectory(prefix="training-flow-test-") as temp:
        for suite in suites:
            test_name = f"{suite}_flow_test.c"
            elf_path = Path(temp) / f"{suite}-test.elf"
            source_files = [str(root / f"main/{suite}_flow.c")]
            if suite == "motion":
                source_files.append(str(root / "main/motion_score.c"))
            subprocess.run(
                [
                    args.cc,
                    "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                    "-ffreestanding", "-fno-builtin", "-fno-pic",
                    "-msmall-data-limit=0", "-march=rv32im", "-mabi=ilp32",
                    "-nostdlib", "-Wl,-Ttext=0x10000", "-Wl,-e,main",
                    "-Wl,--no-relax", "-I", str(root / "main"),
                    *source_files,
                    str(root / f"tests/{test_name}"),
                    "-lc", "-lgcc", "-o", str(elf_path),
                ],
                check=True,
            )
            run_test(elf_path, test_name)
            print("PASS: motion timing boundaries and T4-T7 score tests" if suite == "motion"
                  else "PASS: reveal timing boundaries and lifecycle")


if __name__ == "__main__":
    main()
