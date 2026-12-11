# Ataegina Console - XSDB Multi-Game Loader
# Run from repo root inside xsdb (after selecting the ARM/Zynq target):
#   source firmware/gui/dist/load_all.tcl

dow -data firmware/gui/dist/gui.bin        0x10000000
dow -data firmware/gui/dist/pong.bin       0x10200000
dow -data firmware/gui/dist/raycast.bin    0x10400000
dow -data firmware/gui/dist/mandelbrot.bin 0x10600000
dow -data firmware/gui/dist/bad_apple.bin  0x10800000
dow -data firmware/gui/dist/gbc.bin        0x10A00000
dow -data firmware/gui/dist/gameboy.bin    0x10C00000
dow -data firmware/gui/dist/music.bin      0x10E00000
dow -data firmware/gui/dist/doom.bin       0x12000000

# Game Assets
# dow -data firmware/doom/doom1.wad 0x11000000   ;# Place doom1.wad here to enable DOOM
dow -data firmware/bad_apple/bad_apple.bapp 0x19000000
dow -data "firmware/gbc/Grand Theft Auto (USA) (GB Compatible).gbc" 0x13800000
dow -data "firmware/gameboy/Kirby's Dream Land 2 (USA, Europe) (SGB Enhanced).gb" 0x14000000
dow -data "firmware/gameboy/Legend of Zelda, The - Link's Awakening (USA, Europe) (Rev 2).gb" 0x14200000
dow -data "firmware/gameboy/Mortal Kombat II (USA, Europe).gb" 0x14400000
dow -data "firmware/gameboy/Pokemon - Yellow Version - Special Pikachu Edition (USA, Europe) (GBC,SGB Enhanced).gb" 0x14600000
dow -data "firmware/music/music_pack.bin" 0x1D000000

# Start ARM PS UART1 -> DDR3 Keyboard Bridge (single micro-USB cable)
dow firmware/gui/dist/ps_kbd.elf
con
