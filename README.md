# Ataegina CPU, a 5-Stage Pipelined RISC-V (RV32IM) Console on Zybo Z7-10

A custom 32-bit **RV32IM** 5-stage pipelined RISC-V System-on-Chip written in VHDL for the **Digilent Zybo Z7-10** (`xc7z010clg400-1`). It runs bare-metal C games and emulators directly from DDR3, including but not limited to (in theory anw) **DOOM**, **Game Boy / Game Boy Color**, **Bad Apple!!** , and **Pong**—all selectable from an on-screen **Ataegina Console** launcher over **720p HDMI** and **SSM2603 I2S audio**.

> **Full Technical Report:** [Laporan Final Project PSD](https://docs.google.com/document/d/1cUNHN5d0sxAqkgZ3cqgA--g4NSje-ytmSCaONQmPOuE/edit?tab=t.0)

---

## Key Features

| Feature | Specification |
| :--- | :--- |
| **Target Board** | Digilent Zybo Z7-10 (`xc7z010clg400-1`) |
| **CPU Core** | 5-stage pipelined **RV32IM** (`IF → ID → EX → MEM → WB`) with `MEM/WB → EX` forwarding, `WB → ID` bypass, load-use stall, and 2-stage branch flush |
| **RV32M Hardware** | 2-cycle registered DSP48E1 multiplier (`MUL*`) + 32-cycle restoring divider (`DIV*`/`REM*`) |
| **Clock Domains** | `125 MHz` board osc → `73.75 MHz` CPU, `73.75 MHz` HDMI Pixel, `368.75 MHz` TMDS Serial |
| **Memory & Cache** | 16 KB I-Cache + 16 KB Write-Back D-Cache (4-word line buffers, 4-beat AXI4 bursts) → Zynq PS `S_AXI_HP0` → 1 GB DDR3 (`256 MB` window mapped at `0x1000_0000`–`0x1FFF_FFFF`, `0x10FF_xxxx` uncached bypass for USB keyboard) |
| **Video Output** | `1280×720` (720p) HDMI/DVI scaled 4× from `320×180` RGB332 dual-port BRAM VRAM (`64 KB`) |
| **Audio Output** | SSM2603 I2S/I2C codec @ `48.014 kHz` with hardware `PCM_FIFO` + 4-track chiptune synth |
| **Boot & Input** | Standalone microSD boot (`BOOT.BIN`), USB OTG HID keyboard (via ARM PS), board buttons (`BTN0`–`BTN3`), and optional `xsdb` JTAG / UART loader |

---

## How It Works

```mermaid
flowchart TB
    CLK125["clk (125 MHz Board Osc)"] --> CG["clock_gen (PLLE2_BASE)"]
    CG -->|"clk0: 368.75 MHz"| SER["OutputSERDES + rgb2dvi"]
    CG -->|"clk1: 73.75 MHz (pixclk)"| TIM["timing_generator (1280x720)"]
    CG -->|"clk2: 73.75 MHz (cpu_clk)"| CPU["CPU_Top (5-Stage RV32IM<br/>IF-ID-EX-MEM-WB + Forwarding/Hazard)"]

    subgraph MEM_SUB["AXI4_Master (32 KB Cache + DDR3 Bridge)"]
        IC["16 KB I-Cache + 4-word ibuf"]
        DC["16 KB Write-Back D-Cache + 4-word dbuf<br/>(0x10FF_xxxx Uncached Bypass)"]
    end

    CPU <-->|"IF: 0x1xxx_xxxx"| IC
    CPU <-->|"MEM: 0x1xxx_xxxx"| DC
    MEM_SUB -->|"axi_stall"| CPU
    MEM_SUB <-->|"32-bit AXI4 (4-beat bursts)"| PS["CPU_wrapper (Zynq PS S_AXI_HP0)"]
    PS <--> DDR["1 GB DDR3 RAM<br/>(256 MB CPU Window)"]

    subgraph VID_SUB["HDMI_Controller"]
        FB["Framebuffer_RAM (64 KB Dual-Port BRAM)<br/>320x180 RGB332"]
        TIM -->|"pixel_x/y, active"| FB
        FB -->|"4x Scale -> 24-bit RGB"| SER
    end

    CPU -->|"MEM: 0x8000_xxxx (VRAM)"| FB
    SER -->|"hdmi_clk/data_p/n"| MON["720p HDMI Monitor"]

    subgraph AUD_SUB["Audio_Top"]
        FIFO["PCM_FIFO (48 kHz Stereo)"]
        SYNTH["Chiptune_Synth (4 Tracks)"]
        I2S["I2S_Transmitter"]
        I2C["SSM2603_I2C_Init"]
        FIFO --> I2S
        SYNTH --> I2S
    end

    CPU -->|"MEM: 0x8002_xxxx (Audio/PCM)"| AUD_SUB
    I2S -->|"ac_mclk/bclk/pblrc/pbdat"| CODEC["SSM2603 Audio Codec"]
    I2C <-->|"ac_scl / ac_sda"| CODEC
```

1. **Boot:** On power-up, the Zynq ARM PS (`SD Card/BOOT.BIN`) loads all game binaries, ROMs, and assets from the microSD card into DDR3, programs the FPGA bitstream (`zybo_top.bit`), and starts polling the USB keyboard into a shared DDR3 mailbox (`0x10FF_0000`).
2. **CPU Execution:** `CPU_Top` resets to `0x0000_0000`, runs a 2-instruction BRAM jump stub (`ddr_boot.s`) to `0x1000_0000`, and launches the **Ataegina Console GUI**.
3. **Video & Audio:** Software renders pixels via standard `SB` stores to `0x8000_0000` and streams 48 kHz stereo audio samples to `PCM_FIFO` at `0x8002_xxxx`, while `HDMI_Controller` and `Audio_Top` scan out video and audio continuously in hardware.

### CPU Microarchitecture (`CPU_Top` — 5-Stage Pipeline)

Following the classic Patterson & Hennessy / Harris & Harris 5-stage RISC-V pipeline (`IF → ID → EX → MEM → WB`) extended with RV32M (`Div_Unit`) and AXI4 stall control:

```mermaid
flowchart LR
    subgraph IF["IF (Fetch)"]
        direction TB
        PCMUX["Mux2<br/>(pc_src_ex)"] --> PC["PC<br/>(en = pc_en)"]
        PC --> ADD4["Adder<br/>(PC + 4)"]
        PC --> IMEM["Instruction_Memory<br/>(4 KB BRAM)<br/>or AXI4 I-Cache"]
        ADD4 --> PCMUX
    end

    IFID["IF/ID<br/>Register<br/>en: !global & !load_use<br/>clr: pc_src_ex"]

    subgraph ID["ID (Decode)"]
        direction TB
        CTRL["Control<br/>(Opcode Decode)"]
        REGS["Registers (32x32)<br/>WB->ID Bypass"]
        IMM["Imm_Gen<br/>(I/S/B/U/J)"]
        HAZ["Hazard_Unit<br/>(load_use_stall)"]
    end

    IDEX["ID/EX<br/>Register<br/>en: !global<br/>clr: pc_src_ex | load_use"]

    subgraph EX["EX (Execute)"]
        direction TB
        FWDA["FwdA Mux<br/>(00/01/10)"] --> ALUA["Mux2 (auipc)"] --> ALU["ALU + ALU_Control"]
        FWDB["FwdB Mux<br/>(00/01/10)"] --> ALUB["Mux2 (alu_src)"] --> ALU
        ALUA --> DIV["Div_Unit<br/>(2-cyc MUL, 32-cyc DIV)"]
        ALUB --> DIV
        ALU --> BR["Branch_And<br/>(pc_src_ex)"]
        TGT["Adder<br/>(Branch/Jump Target)"]
        FWD["Forwarding_Unit"] -.->|"forward_a/b"| FWDA
        FWD -.->|"forward_a/b"| FWDB
    end

    EXMEM["EX/MEM<br/>Register<br/>en: !global"]

    subgraph MEM["MEM (Memory / MMIO)"]
        direction TB
        DMEM["Data_Memory (4 KB)<br/>AXI4 D-Cache (DDR3)<br/>VRAM / Audio / BTN / Timer"]
    end

    MEMWB["MEM/WB<br/>Register<br/>en: !global"]

    subgraph WB["WB (Writeback)"]
        direction TB
        WBMUX["Mux2<br/>(mem_to_reg)"]
    end

    IF --> IFID --> ID --> IDEX --> EX --> EXMEM --> MEM --> MEMWB --> WB

    EXMEM -.->|"MEM -> EX (fwd = 10)"| FWDA
    EXMEM -.->|"MEM -> EX (fwd = 10)"| FWDB
    WBMUX -.->|"WB -> EX (fwd = 01)"| FWDA
    WBMUX -.->|"WB -> EX (fwd = 01)"| FWDB
    WBMUX -.->|"wb_write_data, mem_wb_rd"| REGS
    TGT -.->|"branch_target"| PCMUX
    BR -.->|"flush IF/ID & ID/EX"| IFID
    HAZ -.->|"stall PC & IF/ID, bubble ID/EX"| PC
```

---

## Memory Map

| Address Range | Target | Purpose |
| :--- | :--- | :--- |
| `0x0000_0000` – `0x0000_0FFF` | `Instruction_Memory` (4 KB BRAM) | DDR3 boot stub (`imem.mem`) |
| `0x0000_1000` – `0x0000_1FFF` | `Data_Memory` (4 KB BRAM) | Fast 1-cycle on-chip scratch RAM / emulator hot state |
| `0x1000_0000` – `0x10DF_FFFF` | DDR3 (Cached) | Game slots (`gui`, `pong`, `raycast`, `mandelbrot`, `bad_apple`, `gbc`, `gameboy`) |
| `0x10FF_0000` – `0x10FF_FFFF` | DDR3 (Uncached Bypass) | ARM PS → RISC-V USB Keyboard Mailbox |
| `0x1100_0000` – `0x12FF_FFFF` | DDR3 (Cached) | `doom1.wad` (`0x1100_0000`) & `doom.bin` (`0x1200_0000`) |
| `0x1380_0000` – `0x1627_FFFF` | DDR3 (Cached) | GBC ROM (`0x1380_0000`), GB ROMs (`0x1400_0000+`), SRAM/Saves (`0x1600_0000+`) |
| `0x1900_0000` – `0x1FFF_FFFF` | DDR3 (Cached) | Bad Apple!! HD video + 48 kHz lossless stereo PCM (`bad_apple.bapp`) |
| `0x8000_0000` – `0x8000_FFFF` | `Framebuffer_RAM` (64 KB BRAM) | `320×180` RGB332 HDMI framebuffer |
| `0x8001_0000` / `0x8001_0004` | Board MMIO | `BTN0`–`BTN2` input / 32-bit `TIMER_MS` millisecond counter |
| `0x8002_0000`+ | `Audio_Top` MMIO | Audio track/mute control & 48 kHz `PCM_FIFO` |

---

## Quick Start

### Option 1: Standalone microSD Boot (Recommended)
1. Copy the contents of [`SD Card/`](SD%20Card/) onto a FAT32-formatted microSD card.
2. Set the Zybo Z7-10 boot jumper (`JP5`) to **SD**, connect HDMI, headphones/speakers, and a USB keyboard (optional).
3. Power on the board — the **Ataegina Console** menu boots automatically.

### Option 2: Load via `xsdb` (JTAG)
```tcl
connect
targets -set -filter {name =~ "APU*"}
rst -system
after 500
fpga RISC-V-CPU.runs/impl_1/Zybo_Top.bit
source ps7_init.tcl
ps7_init
ps7_post_config
source firmware/gui/dist/load_all.tcl
```
Press **`BTN3`** on the board to reset the CPU into the GUI.

---

## Repository Structure

```text
RISC-V-CPU/
├── RISC-V-CPU.xpr                         # Vivado 2026.1 project file (Zybo Z7-10)
├── ps7_init.tcl                           # Zynq PS DDR3 initialization script for xsdb
├── RISC-V-CPU.srcs/
│   ├── constrs_1/new/zybo_z7.xdc          # Pinout & clock constraints (HDMI, SSM2603, buttons, LEDs)
│   ├── sources_1/bd/CPU/                  # Zynq PS7 + AXI SmartConnect block design (S_AXI_HP0 -> DDR3)
│   ├── sources_1/new/
│   │   ├── Zybo_Top.vhd                   # FPGA top-level wiring CPU_Top to Zynq PS & board I/O
│   │   ├── CPU_Top.vhd                    # 5-stage pipelined RV32IM core + MMIO + stall logic
│   │   ├── Forwarding_Unit.vhd            # MEM->EX & WB->EX data hazard forwarding
│   │   ├── Hazard_Unit.vhd                # 1-cycle load-use hazard stall detector
│   │   ├── ALU.vhd / ALU_Control.vhd      # RV32I ALU & 5-bit operation decoder
│   │   ├── Div_Unit.vhd                   # 2-cycle DSP48E1 MUL* + 32-cycle DIV*/REM* unit
│   │   ├── Control.vhd / Imm_Gen.vhd      # Instruction decoder & immediate generator
│   │   ├── Registers.vhd / PC.vhd         # 32x32 register file (WB->ID bypass) & Program Counter
│   │   ├── Branch_And.vhd / Adder.vhd / Mux2.vhd / Constants.vhd
│   │   ├── Instruction_Memory.vhd / Data_Memory.vhd  # 4 KB on-chip BRAM IMEM & DMEM
│   │   ├── AXI4_Master.vhd                # 16 KB I-Cache + 16 KB Write-Back D-Cache + AXI4 bridge
│   │   ├── UART_Program_Loader.vhd        # Optional Pmod UART runtime IMEM loader
│   │   ├── HDMI_Controller.vhd            # Top-level 720p HDMI controller
│   │   ├── clock_gen.vhd                  # PLLE2_BASE (368.75 MHz serial, 73.75 MHz pixel & CPU)
│   │   ├── timing_generator.vhd           # 1280x720 sync & pixel coordinate generator
│   │   ├── Framebuffer_RAM.vhd            # Dual-port 64 KB BRAM (320x180 RGB332 -> 4x 720p)
│   │   ├── rgb2dvi.vhd / tmds_encoder.vhd / OutputSERDES.vhd  # TMDS encoding & DDR serialization
│   │   ├── Audio_Top.vhd                  # Top-level SSM2603 audio subsystem
│   │   ├── SSM2603_I2C_Init.vhd           # Power-up I2C codec configurator
│   │   ├── PCM_FIFO.vhd                   # Hardware 48 kHz stereo PCM audio FIFO
│   │   ├── Chiptune_Synth.vhd             # 2-voice, 4-track hardware chiptune synthesizer
│   │   └── I2S_Transmitter.vhd            # 48.014 kHz I2S serial audio transmitter
│   └── sim_1/new/                         # Unit & pipeline testbenches (tb_Pipeline, tb_AXI4_Master, etc.)
├── firmware/
│   ├── ddr_boot.s                         # 2-instruction BRAM stub jumping to 0x1000_0000
│   ├── main.c / raycast.c / mandelbrot.c  # Bare-metal Pong, 3D Raycaster, and Mandelbrot demos
│   ├── common/                            # Shared audio_pcm, gb_apu, and USB keyboard mailbox headers
│   ├── gui/                               # Ataegina Console launcher + build_all.py + load_all.tcl
│   ├── doom/                              # Bare-metal DOOM (doomgeneric) port + PCM sound driver
│   ├── gameboy/                           # Bare-metal Game Boy emulator (Peanut-GB)
│   ├── gbc/                               # Bare-metal Game Boy Color emulator (Walnut-CGB)
│   ├── bad_apple/                         # 4-level grayscale + 48 kHz lossless stereo PCM player & encoder
│   └── sd_boot/                           # Zynq ARM PS standalone microSD bootloader & USB HID host
├── SD Card/                               # Ready-to-copy FAT32 SD card files (BOOT.BIN, zybo_top.bit, games)
└── tools/
    ├── hdmi_sim/                          # GHDL + SDL2 RTL HDMI & DDR3 simulator
    └── keyboard_bridge.py                 # PC-to-Zybo UART keyboard bridge
```
