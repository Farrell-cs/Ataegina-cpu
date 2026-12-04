Ataegina Console - Standalone microSD Card Package (Zybo Z7-10)
===============================================================

1. Format a microSD card (2 GB - 32 GB) as FAT32.
2. Copy ALL files and folders inside this "SD Card" folder to the root of the microSD card.
3. On your Digilent Zybo Z7-10:
   - Set JP5 (Boot Mode) to SD
   - Install JP2 (USB OTG) for HOST mode
   - Plug HDMI into HDMI TX, USB keyboard into USB OTG (USB-A), and insert the microSD card
   - Flip power switch SW4 ON (boots straight into Ataegina OS, no laptop needed!)

Controls:
  - Audio Manager : Shift+5 Mute/Unmute, Shift+6 Vol-, Shift+7 Vol+ (works system-wide;
                    W/S also adjusts VOL in Home Launcher; SW0 mutes codec in hardware)
  - Home Launcher : A/D (or Left/Right) to browse, Enter/Space to launch
  - Return Home   : Backspace (from any game)
  - Save to SD    : Save inside DOOM or Game Boy, then press F12 (wait ~2s)
  - Bad Apple     : Plays embedded audio (re-encode MP4 via encode_bad_apple.py) or built-in theme
  - DOOM          : WASD/Arrows, Q/E strafe, Ctrl/F fire, Space use, 1-7 weapons, Esc menu, Tab map
  - Game Boy      : WASD/Arrows D-pad, Space A, F/Ctrl B, Enter Start, Shift Select,
                    Tab palette, Y toggle frameskip, R reset, Esc switch ROM
  - Game Boy Color: Place .gbc/.gb ROM in gbc/ (and/or gb/), Esc switch ROM,
                    1 toggle frameskip, R reset, Backspace home
