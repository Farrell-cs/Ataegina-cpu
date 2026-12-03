import shutil
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_GCC = r"C:\AMDDesignTools\2026.1\gnu\riscv\nt\bin\riscv64-unknown-elf-gcc.exe"
DEFAULT_OBJCOPY = r"C:\AMDDesignTools\2026.1\gnu\riscv\nt\bin\riscv64-unknown-elf-objcopy.exe"


def find_tool(default_path: str, name: str) -> str:
    if Path(default_path).exists():
        return default_path
    found = shutil.which(name)
    if found:
        return found
    raise FileNotFoundError(f"Could not find {name} at {default_path} or on PATH")


def main():
    gcc = find_tool(DEFAULT_GCC, "riscv64-unknown-elf-gcc")
    objcopy = find_tool(DEFAULT_OBJCOPY, "riscv64-unknown-elf-objcopy")

    subprocess.check_call(
        [
            gcc,
            "-march=rv32im",
            "-mabi=ilp32",
            "-O2",
            "-ffreestanding",
            "-fno-builtin",
            "-Wall",
            "-Wextra",
            "-DUSE_DDR_KEYBOARD",
            "-I../common",
            "-nostdlib",
            "-Wl,--build-id=none",
            "-T", "linker_gui.ld",
            "crt0_gui.s",
            "gfx.c",
            "main.c",
            "-lgcc",
            "-o", "gui.elf",
        ],
        cwd=str(HERE),
    )
    subprocess.check_call([objcopy, "-O", "binary", "gui.elf", "gui.bin"], cwd=str(HERE))
    size = (HERE / "gui.bin").stat().st_size
    print(f"SUCCESS: Built firmware/gui/gui.bin ({size} bytes / {size / 1024.0:.1f} KB)")
    print("Load via xsdb:")
    print("  dow -data firmware/gui/gui.bin 0x10000000")


if __name__ == "__main__":
    main()
