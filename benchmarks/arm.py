"""Reproduce the 32-bit instruction and stack measurements in docs/performance.md."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP

HERE = Path(__file__).resolve().parent
FLASH, RAM = 0x08000000, 0x20000000
TOP, STOP = RAM + 0x40000, FLASH + 0x70000
LAYOUT = """
ENTRY(main)
SECTIONS {
 . = 0x08000000;
 .text : { *(.text*) *(.rodata*) }
 . = 0x20000000;
 .data : { *(.data*) }
 .bss : { *(.bss*) *(COMMON) }
}
"""


def compile_image(tmp, args):
    layout, image = tmp / "map.ld", tmp / "bench.elf"
    layout.write_text(LAYOUT)
    flags = shlex.split(os.environ.get("ARM_CFLAGS", ""))
    if args.assign:
        flags.append("-DBENCH_ASSIGN")
    if args.bytewise:
        flags.append("-DBENCH_BYTEWISE")
    if args.slim:
        flags.extend(["-DSYNCLINK_ENABLE_MANAGER=0", "-DSYNCLINK_ENABLE_DIAGNOSTICS=0"])
    subprocess.run([
        os.environ.get("ARM_CC", "arm-none-eabi-gcc"), "-march=armv7e-m", "-mthumb",
        "-std=c99", "-Os", "-ffunction-sections", "-fdata-sections", "-nostdlib",
        "-Wl,--gc-sections", "-T", layout, "-I", args.src, *flags,
        *sorted(args.src.glob("*.c")), HERE / "target.c", "-lc_nano", "-lgcc", "-o", image,
    ], check=True)
    return image


def measure(image):
    machine = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    machine.mem_map(FLASH, 0x80000)
    machine.mem_map(RAM, TOP - RAM)
    with image.open("rb") as file:
        elf = ELFFile(file)
        for section in elf.iter_sections():
            if section["sh_flags"] & 2 and section.data_size:
                machine.mem_write(section["sh_addr"], section.data())
        symbols = {sym.name: sym["st_value"] for sym in elf.get_section_by_name(".symtab").iter_symbols()}
        print("text", elf.get_section_by_name(".text").data_size, "bytes")

    def trace(cpu, _address, _size, stats):
        stats[0] += 1
        stats[1] = min(stats[1], cpu.reg_read(UC_ARM_REG_SP))

    counters = [0, TOP]
    machine.hook_add(UC_HOOK_CODE, trace, counters)
    print("operation      instructions     stack (B)")
    for name in ("setup", "single", "copy", "feed", "batch", "copy", "feed",
                 "command", "copy", "feed", "copy", "feed", "verify"):
        counters[:] = [0, TOP]
        machine.reg_write(UC_ARM_REG_SP, TOP)
        machine.reg_write(UC_ARM_REG_LR, STOP | 1)
        machine.emu_start(symbols[name] | 1, STOP, count=1000000)
        if machine.reg_read(UC_ARM_REG_PC) != STOP or machine.reg_read(UC_ARM_REG_R0):
            raise RuntimeError(f"{name} did not return success")
        if name not in ("copy", "verify"):
            print(f"{name:10} {counters[0]:16d} {TOP - counters[1]:13d}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--src", type=Path, default=HERE.parent / "src", help="library source directory")
    parser.add_argument("--assign", action="store_true", help="measure updating and sending together")
    parser.add_argument("--bytewise", action="store_true", help="feed one byte per call")
    parser.add_argument("--slim", action="store_true", help="omit management and diagnostic hooks")
    with tempfile.TemporaryDirectory() as directory:
        measure(compile_image(Path(directory), parser.parse_args()))
