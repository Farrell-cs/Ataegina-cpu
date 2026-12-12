"""
Build all Ataegina Console DDR3 slots (Home OS + 6 games) into firmware/gui/dist/
and generate an xsdb TCL script (load_all.tcl) to load everything in one command.
"""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

GUI_DIR = Path(__file__).resolve().parent
FW_DIR = GUI_DIR.parent
DOOM_DIR = FW_DIR / "doom"
BAPP_DIR = FW_DIR / "bad_apple"
GBC_DIR = FW_DIR / "gbc"
GB_DIR = FW_DIR / "gameboy"
MUSIC_DIR = FW_DIR / "music"
PS_KBD_DIR = FW_DIR / "ps_kbd"
DIST_DIR = GUI_DIR / "dist"
LD_DIR = DIST_DIR / "ld"

sys.path.insert(0, str(PS_KBD_DIR))
from build_ps_kbd import build_ps_kbd  # noqa: E402

DEFAULT_GCC = r"C:\AMDDesignTools\2026.1\gnu\riscv\nt\bin\riscv64-unknown-elf-gcc.exe"
DEFAULT_OBJCOPY = r"C:\AMDDesignTools\2026.1\gnu\riscv\nt\bin\riscv64-unknown-elf-objcopy.exe"

LINKER_TEMPLATE = """ENTRY(_start)

MEMORY
{{
    DDR (rwx) : ORIGIN = 0x{origin:08X}, LENGTH = {length}
}}

SECTIONS
{{
    .text : ALIGN(4) {{
        KEEP(*(.text.init))
        *(.text*)
    }} > DDR

    .rodata : ALIGN(4) {{
        *(.rodata*)
        *(.srodata*)
    }} > DDR

    .data : ALIGN(4) {{
        *(.data*)
        *(.sdata*)
    }} > DDR

    .bss (NOLOAD) : ALIGN(4) {{
        _bss_start = .;
        *(.sbss*)
        *(.bss*)
        *(COMMON)
        _bss_end = .;
    }} > DDR

    . = ALIGN(16);
    _end = .;
    end = .;

    _stack_top = ORIGIN(DDR) + LENGTH(DDR) - 16;

    /DISCARD/ : {{
        *(.note*)
        *(.comment)
        *(.riscv.attributes)
    }}
}}
"""

DOOM_EXCLUDE_PREFIXES = (
    "doomgeneric_",
    "i_allegromusic",
    "i_allegrosound",
    "i_sdlmusic",
    "i_sdlsound",
)


def find_tool(default_path: str, name: str) -> str:
    if Path(default_path).exists():
        return default_path
    found = shutil.which(name)
    if found:
        return found
    raise FileNotFoundError(f"Could not find {name} at {default_path} or on PATH")


def write_linker_script(name: str, origin: int, length: str) -> Path:
    LD_DIR.mkdir(parents=True, exist_ok=True)
    path = LD_DIR / f"{name}.ld"
    path.write_text(LINKER_TEMPLATE.format(origin=origin, length=length), encoding="ascii")
    return path


def build_binary(
    gcc: str,
    objcopy: str,
    name: str,
    origin: int,
    length: str,
    sources: list[str],
    cflags: list[str],
    libs: list[str],
    cwd: Path,
) -> Path:
    ld_script = write_linker_script(name, origin, length)
    elf_path = DIST_DIR / f"{name}.elf"
    bin_path = DIST_DIR / f"{name}.bin"

    def rel_arg(p: str | Path) -> str:
        return Path(os.path.relpath(Path(p).resolve(), cwd.resolve())).as_posix()

    rel_sources = [rel_arg(s) if Path(s).is_absolute() else s for s in sources]

    cmd = [
        gcc,
        "-march=rv32im",
        "-mabi=ilp32",
        "-O2",
        "-ffunction-sections",
        "-fdata-sections",
        "-Wl,--gc-sections",
        "-Wl,--build-id=none",
        "-T", rel_arg(ld_script),
        *cflags,
        *rel_sources,
        *libs,
        "-o", rel_arg(elf_path),
    ]
    subprocess.check_call(cmd, cwd=str(cwd))
    subprocess.check_call([objcopy, "-O", "binary", rel_arg(elf_path), rel_arg(bin_path)], cwd=str(cwd))
    size_kb = bin_path.stat().st_size / 1024.0
    print(f"  [OK] {name:12s} @ 0x{origin:08X} ({size_kb:6.1f} KB)")
    return bin_path


def main():
    parser = argparse.ArgumentParser(description="Build Ataegina Console DDR3 suite.")
    parser.add_argument("--sim-fast", action="store_true", help="Compile GUI and Pong with -DSIM_FAST (eliminates multi-million-cycle waits in GHDL).")
    parser.add_argument("--gui-only", action="store_true", help="Only rebuild gui.bin (fast iteration).")
    args = parser.parse_args()

    gcc = find_tool(DEFAULT_GCC, "riscv64-unknown-elf-gcc")
    objcopy = find_tool(DEFAULT_OBJCOPY, "riscv64-unknown-elf-objcopy")
    DIST_DIR.mkdir(parents=True, exist_ok=True)

    crt0 = str(GUI_DIR / "crt0_gui.s")
    bare_cflags = ["-ffreestanding", "-fno-builtin", "-nostdlib", "-DUSE_DDR_KEYBOARD"]
    sim_flag = ["-DSIM_FAST"] if args.sim_fast else []

    mode_str = " (SIM_FAST)" if args.sim_fast else " (FPGA hardware timings)"
    print(f"Building Ataegina Console DDR3 Suite{mode_str}...")

    # 1. Home OS (0x10000000)
    build_binary(
        gcc, objcopy, "gui", 0x10000000, "2M",
        [crt0, str(GUI_DIR / "gfx.c"), str(FW_DIR / "common" / "audio_pcm.c"), str(GUI_DIR / "main.c")],
        [*bare_cflags, "-I../common", *sim_flag],
        ["-lgcc"],
        GUI_DIR,
    )

    if args.gui_only:
        return

    # 2. Pong (0x10200000, compiled for 320x180 VRAM)
    build_binary(
        gcc, objcopy, "pong", 0x10200000, "2M",
        [crt0, str(FW_DIR / "common" / "audio_pcm.c"), str(FW_DIR / "main.c")],
        [*bare_cflags, "-Icommon", *sim_flag, "-DSCREEN_W=320", "-DSCREEN_H=180"],
        ["-lgcc"],
        FW_DIR,
    )

    # 3. Raycaster (0x10400000)
    build_binary(
        gcc, objcopy, "raycast", 0x10400000, "2M",
        [crt0, str(FW_DIR / "common" / "audio_pcm.c"), str(FW_DIR / "raycast.c")],
        [*bare_cflags, "-Icommon"],
        ["-lgcc"],
        FW_DIR,
    )

    # 4. Mandelbrot (0x10600000)
    build_binary(
        gcc, objcopy, "mandelbrot", 0x10600000, "2M",
        [crt0, str(FW_DIR / "common" / "audio_pcm.c"), str(FW_DIR / "mandelbrot.c")],
        [*bare_cflags, "-Icommon"],
        ["-lgcc"],
        FW_DIR,
    )

    # 5. Bad Apple player (0x10800000, HD video+audio stream at 0x19000000)
    build_binary(
        gcc, objcopy, "bad_apple", 0x10800000, "2M",
        [crt0, str(FW_DIR / "common" / "audio_pcm.c"), str(BAPP_DIR / "bad_apple.c")],
        [*bare_cflags, "-I../common", "-DVIDEO_BASE_ADDR=0x19000000U"],
        ["-lgcc"],
        BAPP_DIR,
    )

    # 5b. Game Boy Color emulator (Walnut-CGB, 0x10A00000, .gbc/.gb ROM at 0x13800000)
    build_binary(
        gcc, objcopy, "gbc", 0x10A00000, "2M",
        [
            crt0,
            str(GBC_DIR / "gbc_ui.c"),
            str(FW_DIR / "common" / "audio_pcm.c"),
            str(FW_DIR / "common" / "gb_apu.c"),
            str(GBC_DIR / "gbc.c"),
        ],
        [*bare_cflags, "-O3", "-flto", "-I../common", "-DGBC_ROM_ADDR=0x13800000U"],
        ["-lgcc"],
        GBC_DIR,
    )

    # 5c. Game Boy Emulator (Peanut-GB, 0x10C00000, multi-ROM slots at 0x14000000+)
    build_binary(
        gcc, objcopy, "gameboy", 0x10C00000, "2M",
        [
            crt0,
            str(GUI_DIR / "gfx.c"),
            str(FW_DIR / "common" / "audio_pcm.c"),
            str(FW_DIR / "common" / "gb_apu.c"),
            str(GB_DIR / "gb_riscv.c"),
        ],
        ["-O3", "-flto", *bare_cflags, "-I../common", "-I../gui"],
        ["-lgcc"],
        GB_DIR,
    )

    # 5d. Spotify-style Music Player (0x10E00000, music_pack.bin at 0x1D000000)
    build_binary(
        gcc, objcopy, "music", 0x10E00000, "1920K",
        [
            crt0,
            str(GUI_DIR / "gfx.c"),
            str(FW_DIR / "common" / "audio_pcm.c"),
            str(MUSIC_DIR / "music.c"),
        ],
        ["-O2", *bare_cflags, "-I../common", "-I../gui", "-DMUSIC_PACK_ADDR=0x1D000000U"],
        ["-lgcc"],
        MUSIC_DIR,
    )

    # 6. DOOM (0x12000000, WAD remains at 0x11000000)
    doom_c_files = sorted(
        f.name for f in DOOM_DIR.glob("*.c")
        if not f.name.startswith(DOOM_EXCLUDE_PREFIXES) or f.name == "doomgeneric_riscv.c"
    )
    build_binary(
        gcc, objcopy, "doom", 0x12000000, "16M",
        [str(DOOM_DIR / "crt0_ddr.s"), str(FW_DIR / "common" / "audio_pcm.c"), *doom_c_files],
        [
            "-O3",
            "-flto",
            "-DFEATURE_SOUND",
            "-DRISCV_DIRECT_RGB332",
            "-DDOOMGENERIC_RESX=320",
            "-DDOOMGENERIC_RESY=200",
            "-DFORCE_SOFTWARE_RENDERER",
            "-DUSE_DDR_KEYBOARD",
            "-I../common",
            "-nostartfiles",
        ],
        ["-lc", "-lm", "-lgcc"],
        DOOM_DIR,
    )

    # 7. Zynq ARM PS UART1 -> DDR3 Keyboard Bridge (0x00100000)
    ps_kbd_elf = build_ps_kbd(DIST_DIR / "ps_kbd.elf")

    # Generate xsdb load script
    repo_root = FW_DIR.parent
    def rel(p: Path) -> str:
        return p.relative_to(repo_root).as_posix()

    wad_path = DOOM_DIR / "doom1.wad"
    bapp_data_candidates = list(BAPP_DIR.glob("*.bapp")) + [BAPP_DIR / "bad_apple_video.bin"]
    bapp_data = next((p for p in bapp_data_candidates if p.exists()), None)
    gb_roms = sorted(GB_DIR.glob("*.gb"))[:16]
    gbc_rom_candidates = sorted(GBC_DIR.glob("*.gbc")) + sorted(GBC_DIR.glob("*.gb"))
    gbc_rom = next((p for p in gbc_rom_candidates if p.exists()), None)
    music_pack = MUSIC_DIR / "music_pack.bin"
    pack_exe = repo_root / "tools" / "pack_music.exe"
    if pack_exe.exists() and list((MUSIC_DIR / "songs").glob("*.flac")):
        subprocess.check_call([str(pack_exe), str(MUSIC_DIR / "songs"), str(music_pack)], cwd=str(repo_root))

    tcl_lines = [
        "# Ataegina Console - XSDB Multi-Game Loader",
        "# Run from repo root inside xsdb (after selecting the ARM/Zynq target):",
        "#   source firmware/gui/dist/load_all.tcl",
        "",
        f"dow -data {rel(DIST_DIR / 'gui.bin')}        0x10000000",
        f"dow -data {rel(DIST_DIR / 'pong.bin')}       0x10200000",
        f"dow -data {rel(DIST_DIR / 'raycast.bin')}    0x10400000",
        f"dow -data {rel(DIST_DIR / 'mandelbrot.bin')} 0x10600000",
        f"dow -data {rel(DIST_DIR / 'bad_apple.bin')}  0x10800000",
        f"dow -data {rel(DIST_DIR / 'gbc.bin')}        0x10A00000",
        f"dow -data {rel(DIST_DIR / 'gameboy.bin')}    0x10C00000",
        f"dow -data {rel(DIST_DIR / 'music.bin')}      0x10E00000",
        f"dow -data {rel(DIST_DIR / 'doom.bin')}       0x12000000",
        "",
        "# Game Assets",
    ]
    if wad_path.exists():
        tcl_lines.append(f"dow -data {rel(wad_path)} 0x11000000")
    else:
        tcl_lines.append("# dow -data firmware/doom/doom1.wad 0x11000000   ;# Place doom1.wad here to enable DOOM")

    if bapp_data is not None:
        tcl_lines.append(f"dow -data {rel(bapp_data)} 0x19000000")
    else:
        tcl_lines.append("# dow -data firmware/bad_apple/bad_apple.bapp 0x19000000 ;# Encode video to enable Bad Apple")

    if gbc_rom is not None:
        tcl_lines.append(f'dow -data "{rel(gbc_rom)}" 0x13800000')
    else:
        tcl_lines.append("# dow -data firmware/gbc/game.gbc 0x13800000     ;# Place a .gbc or .gb ROM in firmware/gbc/")

    if gb_roms:
        for idx, rom_path in enumerate(gb_roms):
            slot_addr = 0x14000000 + idx * 0x00200000
            tcl_lines.append(f'dow -data "{rel(rom_path)}" 0x{slot_addr:08X}')
    else:
        tcl_lines.append("# dow -data firmware/gameboy/game.gb 0x14000000  ;# Place up to 16 .gb ROMs in firmware/gameboy/")

    if music_pack.exists():
        tcl_lines.append(f'dow -data "{rel(music_pack)}" 0x1D000000')
    else:
        tcl_lines.append("# dow -data firmware/music/music_pack.bin 0x1D000000 ;# Place .flac files in firmware/music/songs/")

    tcl_lines.extend([
        "",
        "# Start ARM PS UART1 -> DDR3 Keyboard Bridge (single micro-USB cable)",
        f"dow {rel(ps_kbd_elf)}",
        "con",
        "",
    ])
    tcl_path = DIST_DIR / "load_all.tcl"
    tcl_path.write_text("\n".join(tcl_lines), encoding="ascii")

    print(f"\nSUCCESS! Generated XSDB loader: {rel(tcl_path)}")


if __name__ == "__main__":
    main()
