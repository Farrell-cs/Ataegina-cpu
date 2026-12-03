"""
Build the bare-metal Zynq-7000 ARM PS UART1 -> DDR3 keyboard bridge (ps_kbd.elf).
"""

import shutil
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_ARM_GCC = r"C:\AMDDesignTools\2026.1\gnu\aarch32\nt\gcc-arm-none-eabi\bin\arm-none-eabi-gcc.exe"


def find_arm_gcc() -> str:
    if Path(DEFAULT_ARM_GCC).exists():
        return DEFAULT_ARM_GCC
    for name in ("arm-none-eabi-gcc", "arm-xilinx-eabi-gcc"):
        found = shutil.which(name)
        if found:
            return found
    raise FileNotFoundError(
        f"Could not find arm-none-eabi-gcc at {DEFAULT_ARM_GCC} or on PATH"
    )


def build_ps_kbd(out_elf: Path | None = None) -> Path:
    gcc = find_arm_gcc()
    local_elf = HERE / "ps_kbd.elf"

    # Use relative filenames so spaces in parent directory paths don't trip
    # Xilinx's arm-none-eabi-gcc wrapper executable.
    cmd = [
        gcc,
        "-mcpu=cortex-a9",
        "-marm",
        "-O2",
        "-ffreestanding",
        "-fno-builtin",
        "-Wall",
        "-Wextra",
        "-nostdlib",
        "-Wl,--build-id=none",
        "-T", "linker.ld",
        "start.S",
        "ps_kbd.c",
        "-o", "ps_kbd.elf",
    ]
    subprocess.check_call(cmd, cwd=str(HERE))

    elf_path = out_elf if out_elf is not None else local_elf
    if elf_path.resolve() != local_elf.resolve():
        elf_path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(local_elf, elf_path)

    size = elf_path.stat().st_size
    print(f"  [OK] {'ps_kbd.elf':12s} @ 0x00100000 ({size / 1024.0:6.1f} KB, ARM PS UART1 bridge)")
    return elf_path


if __name__ == "__main__":
    build_ps_kbd()
