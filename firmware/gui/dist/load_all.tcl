# Ataegina Console - XSDB Multi-Game Loader
# Run from repo root inside xsdb (after selecting the ARM/Zynq target):
#   source firmware/gui/dist/load_all.tcl

dow -data firmware/gui/dist/gui.bin        0x10000000
dow -data firmware/gui/dist/pong.bin       0x10200000
dow -data firmware/gui/dist/raycast.bin    0x10400000
dow -data firmware/gui/dist/mandelbrot.bin 0x10600000
dow -data firmware/gui/dist/bad_apple.bin  0x10800000
dow -data firmware/gui/dist/gbc.bin        0x10A00000
dow -data firmware/gui/dist/doom.bin       0x12000000

# Game Assets
# dow -data firmware/doom/doom1.wad 0x11000000   ;# Place doom1.wad here to enable DOOM
dow -data firmware/bad_apple/bad_apple.bapp 0x13000000
dow -data "firmware/gbc/Tetris DX (World) (SGB Enhanced) (GB Compatible).gbc" 0x13800000

# Start ARM PS UART1 -> DDR3 Keyboard Bridge (single micro-USB cable)
dow firmware/gui/dist/ps_kbd.elf
con
