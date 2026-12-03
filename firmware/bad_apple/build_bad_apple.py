import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
DOOM_DIR = HERE.parent / "doom"
GCC = r"C:\AMDDesignTools\2026.1\gnu\riscv\nt\bin\riscv64-unknown-elf-gcc.exe"
OBJCOPY = r"C:\AMDDesignTools\2026.1\gnu\riscv\nt\bin\riscv64-unknown-elf-objcopy.exe"

subprocess.check_call(
    [
        GCC,
        "-march=rv32im",
        "-mabi=ilp32",
        "-O2",
        "-DUSE_DDR_KEYBOARD",
        "-I../common",
        "-nostdlib",
        "-Wl,--build-id=none",
        "-T", "../doom/linker_ddr.ld",
        "../doom/crt0_ddr.s",
        "bad_apple.c",
        "-o", "bad_apple.elf",
    ],
    cwd=HERE,
)
subprocess.check_call([OBJCOPY, "-O", "binary", "bad_apple.elf", "bad_apple.bin"], cwd=HERE)
size = (HERE / "bad_apple.bin").stat().st_size
print(f"SUCCESS: Built bad_apple.bin ({size} bytes)")
