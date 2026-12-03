"""
Ataegina Laptop Keyboard Bridge (Single Micro-USB Cable via Zybo Z7-10 PS UART1)

Captures live key press/release events on your laptop and streams a 16-bit
held-key bitmask over the Zybo's built-in USB-UART COM port (115200 8N1) to
the ARM PS bridge (ps_kbd.elf), which publishes it to DDR3 (0x10FF0000) for
the RISC-V CPU.

Works out of the box on Windows with Python's standard library (tkinter +
Win32 ctypes serial fallback) — no pip installs required. Also uses pyserial
automatically if installed.

Usage:
    python tools/keyboard_bridge.py
    python tools/keyboard_bridge.py --port COM4
    python tools/keyboard_bridge.py --list
"""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import sys
import tkinter as tk
from tkinter import ttk

try:
    import serial  # type: ignore
    import serial.tools.list_ports  # type: ignore
    HAS_PYSERIAL = True
except ImportError:
    HAS_PYSERIAL = False


# ---------------------------------------------------------------------------
# Protocol & Key Bitmask (must match firmware/common/keyboard.h)
# ---------------------------------------------------------------------------
PKT_SYNC = 0xAA
PKT_EXT  = 0xAB
PKT_PING = 0x55

KBD_UP       = 1 << 0   # W / Up
KBD_DOWN     = 1 << 1   # S / Down
KBD_LEFT     = 1 << 2   # A / Left
KBD_RIGHT    = 1 << 3   # D / Right
KBD_STRAFE_L = 1 << 4   # Q
KBD_STRAFE_R = 1 << 5   # E
KBD_FIRE     = 1 << 6   # Ctrl / F / J
KBD_USE      = 1 << 7   # Space
KBD_ENTER    = 1 << 8   # Enter
KBD_ESC      = 1 << 9   # Esc
KBD_RUN      = 1 << 10  # Shift
KBD_RESET    = 1 << 11  # R
KBD_HOME     = 1 << 12  # Backspace
KBD_TAB      = 1 << 13  # Tab
KBD_YES      = 1 << 14  # Y
KBD_NO       = 1 << 15  # N
KBD_1        = 1 << 16  # 1 (Weapon 1)
KBD_2        = 1 << 17  # 2 (Weapon 2)
KBD_3        = 1 << 18  # 3 (Weapon 3)
KBD_4        = 1 << 19  # 4 (Weapon 4)
KBD_5        = 1 << 20  # 5 (Weapon 5)
KBD_6        = 1 << 21  # 6 (Weapon 6)
KBD_7        = 1 << 22  # 7 (Weapon 7)

KEYSYM_TO_BIT: dict[str, int] = {
    "w": KBD_UP,
    "up": KBD_UP,
    "s": KBD_DOWN,
    "down": KBD_DOWN,
    "a": KBD_LEFT,
    "left": KBD_LEFT,
    "d": KBD_RIGHT,
    "right": KBD_RIGHT,
    "q": KBD_STRAFE_L,
    "e": KBD_STRAFE_R,
    "control_l": KBD_FIRE,
    "control_r": KBD_FIRE,
    "f": KBD_FIRE,
    "j": KBD_FIRE,
    "space": KBD_USE,
    "return": KBD_ENTER,
    "kp_enter": KBD_ENTER,
    "escape": KBD_ESC,
    "shift_l": KBD_RUN,
    "shift_r": KBD_RUN,
    "r": KBD_RESET,
    "backspace": KBD_HOME,
    "tab": KBD_TAB,
    "y": KBD_YES,
    "n": KBD_NO,
    "1": KBD_1,
    "kp_1": KBD_1,
    "2": KBD_2,
    "kp_2": KBD_2,
    "3": KBD_3,
    "kp_3": KBD_3,
    "4": KBD_4,
    "kp_4": KBD_4,
    "5": KBD_5,
    "kp_5": KBD_5,
    "6": KBD_6,
    "kp_6": KBD_6,
    "7": KBD_7,
    "kp_7": KBD_7,
}

KEY_BADGES: list[tuple[str, int]] = [
    ("W / Up", KBD_UP),
    ("S / Down", KBD_DOWN),
    ("A / Left", KBD_LEFT),
    ("D / Right", KBD_RIGHT),
    ("Q Strafe L", KBD_STRAFE_L),
    ("E Strafe R", KBD_STRAFE_R),
    ("Ctrl / F Fire", KBD_FIRE),
    ("Space Use", KBD_USE),
    ("Enter", KBD_ENTER),
    ("Esc Menu", KBD_ESC),
    ("Shift Run", KBD_RUN),
    ("Tab Map", KBD_TAB),
    ("R Reset", KBD_RESET),
    ("Bksp Home", KBD_HOME),
    ("Y Yes/+", KBD_YES),
    ("N No/-", KBD_NO),
    ("1 Fist", KBD_1),
    ("2 Pistol", KBD_2),
    ("3 Shotgun", KBD_3),
    ("4 Chaingun", KBD_4),
    ("5 Rocket", KBD_5),
    ("6 Plasma", KBD_6),
    ("7 BFG", KBD_7),
]


def encode_packet(mask: int) -> bytes:
    lo = mask & 0xFF
    hi = (mask >> 8) & 0xFF
    chk = (PKT_SYNC ^ lo ^ hi) & 0xFF
    ext = (mask >> 16) & 0xFF
    ext_chk = (PKT_EXT ^ ext) & 0xFF
    return bytes((PKT_SYNC, lo, hi, chk, PKT_EXT, ext, ext_chk))


# ---------------------------------------------------------------------------
# Serial Port Abstraction (pyserial OR zero-dependency Win32 ctypes fallback)
# ---------------------------------------------------------------------------
def list_serial_ports() -> list[tuple[str, str]]:
    """Return list of (port_name, description) sorted nicely."""
    if HAS_PYSERIAL:
        ports = []
        for p in serial.tools.list_ports.comports():
            ports.append((p.device, p.description or p.device))
        return sorted(ports, key=lambda x: x[0])

    if sys.platform == "win32":
        import winreg

        ports = []
        try:
            with winreg.OpenKey(
                winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DEVICEMAP\SERIALCOMM"
            ) as key:
                idx = 0
                while True:
                    try:
                        name, val, _ = winreg.EnumValue(key, idx)
                        ports.append((str(val), f"{val} ({name})"))
                        idx += 1
                    except OSError:
                        break
        except OSError:
            pass
        return sorted(ports, key=lambda x: (len(x[0]), x[0]))

    return []


class Win32Serial:
    """Minimal non-blocking Win32 COM port wrapper using kernel32.dll."""

    GENERIC_READ = 0x80000000
    GENERIC_WRITE = 0x40000000
    OPEN_EXISTING = 3
    INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
    PURGE_TXCLEAR = 0x0004
    PURGE_RXCLEAR = 0x0008

    class DCB(ctypes.Structure):
        _fields_ = [
            ("DCBlength", wintypes.DWORD),
            ("BaudRate", wintypes.DWORD),
            ("fBits", wintypes.DWORD),
            ("wReserved", wintypes.WORD),
            ("XonLim", wintypes.WORD),
            ("XoffLim", wintypes.WORD),
            ("ByteSize", wintypes.BYTE),
            ("Parity", wintypes.BYTE),
            ("StopBits", wintypes.BYTE),
            ("XonChar", ctypes.c_char),
            ("XoffChar", ctypes.c_char),
            ("ErrorChar", ctypes.c_char),
            ("EofChar", ctypes.c_char),
            ("EvtChar", ctypes.c_char),
            ("wReserved1", wintypes.WORD),
        ]

    class COMMTIMEOUTS(ctypes.Structure):
        _fields_ = [
            ("ReadIntervalTimeout", wintypes.DWORD),
            ("ReadTotalTimeoutMultiplier", wintypes.DWORD),
            ("ReadTotalTimeoutConstant", wintypes.DWORD),
            ("WriteTotalTimeoutMultiplier", wintypes.DWORD),
            ("WriteTotalTimeoutConstant", wintypes.DWORD),
        ]

    def __init__(self, port: str, baud: int = 115200):
        self._k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        self._k32.CreateFileW.restype = wintypes.HANDLE
        dev_path = port if port.startswith(r"\\.") else rf"\\.\{port}"
        handle = self._k32.CreateFileW(
            dev_path,
            self.GENERIC_READ | self.GENERIC_WRITE,
            0,
            None,
            self.OPEN_EXISTING,
            0,
            None,
        )
        if handle == self.INVALID_HANDLE_VALUE or not handle:
            err = ctypes.get_last_error()
            raise OSError(f"Failed to open {port} (Win32 error {err})")

        self._handle = handle
        try:
            dcb = self.DCB()
            dcb.DCBlength = ctypes.sizeof(dcb)
            if not self._k32.GetCommState(handle, ctypes.byref(dcb)):
                raise OSError("GetCommState failed")

            dcb.BaudRate = baud
            dcb.ByteSize = 8
            dcb.Parity = 0    # NOPARITY
            dcb.StopBits = 0  # ONESTOPBIT
            dcb.fBits = 0x0001  # fBinary = 1, no flow control
            if not self._k32.SetCommState(handle, ctypes.byref(dcb)):
                raise OSError("SetCommState failed")

            # Non-blocking reads (return immediately with whatever is buffered)
            timeouts = self.COMMTIMEOUTS(
                ReadIntervalTimeout=0xFFFFFFFF,
                ReadTotalTimeoutMultiplier=0,
                ReadTotalTimeoutConstant=0,
                WriteTotalTimeoutMultiplier=0,
                WriteTotalTimeoutConstant=50,
            )
            self._k32.SetCommTimeouts(handle, ctypes.byref(timeouts))
            self._k32.PurgeComm(handle, self.PURGE_RXCLEAR | self.PURGE_TXCLEAR)
        except Exception:
            self.close()
            raise

    def write(self, data: bytes) -> int:
        written = wintypes.DWORD(0)
        ok = self._k32.WriteFile(
            self._handle, data, len(data), ctypes.byref(written), None
        )
        if not ok:
            raise OSError(f"WriteFile failed (Win32 error {ctypes.get_last_error()})")
        return written.value

    def read_available(self, max_bytes: int = 64) -> bytes:
        buf = ctypes.create_string_buffer(max_bytes)
        got = wintypes.DWORD(0)
        ok = self._k32.ReadFile(
            self._handle, buf, max_bytes, ctypes.byref(got), None
        )
        if not ok:
            return b""
        return buf.raw[: got.value]

    def close(self) -> None:
        if getattr(self, "_handle", None):
            self._k32.CloseHandle(self._handle)
            self._handle = None


class PySerialWrapper:
    def __init__(self, port: str, baud: int = 115200):
        self._ser = serial.Serial(port=port, baudrate=baud, timeout=0, write_timeout=0.1)

    def write(self, data: bytes) -> int:
        return int(self._ser.write(data))

    def read_available(self, max_bytes: int = 64) -> bytes:
        n = self._ser.in_waiting
        if n <= 0:
            return b""
        return self._ser.read(min(n, max_bytes))

    def close(self) -> None:
        if getattr(self, "_ser", None):
            self._ser.close()
            self._ser = None


def open_serial(port: str, baud: int):
    if HAS_PYSERIAL:
        return PySerialWrapper(port, baud)
    if sys.platform == "win32":
        return Win32Serial(port, baud)
    raise RuntimeError("Install pyserial (`pip install pyserial`) on non-Windows platforms.")


# ---------------------------------------------------------------------------
# Tkinter Controller UI
# ---------------------------------------------------------------------------
class KeyboardBridgeApp:
    def __init__(self, root: tk.Tk, initial_port: str | None, baud: int, test_mode: bool):
        self.root = root
        self.baud = baud
        self.test_mode = test_mode
        self.ser = None
        self.zybo_ack = False
        self.pressed_by_keycode: dict[int, int] = {}
        self.current_mask = 0
        self.last_sent_mask = -1
        self.badge_widgets: dict[int, tk.Label] = {}

        self.root.title("Ataegina Keyboard Controller (Zybo Z7-10 USB-UART)")
        self.root.configure(bg="#11161d")
        self.root.geometry("640x430")
        self.root.minsize(580, 390)

        self._build_ui()
        self._refresh_ports(select_port=initial_port)

        self.root.bind("<KeyPress>", self._on_key_press)
        self.root.bind("<KeyRelease>", self._on_key_release)
        self.root.bind("<FocusOut>", self._on_focus_out)
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)

        if not self.test_mode and self.port_var.get():
            self._connect()

        self._tick_keepalive()
        self._tick_ping()

    def _build_ui(self) -> None:
        bg = "#11161d"
        panel = "#1a222d"
        fg = "#e6edf3"
        sub = "#8b949e"

        top = tk.Frame(self.root, bg=panel, padx=12, pady=10)
        top.pack(fill="x")

        tk.Label(top, text="Port:", bg=panel, fg=fg, font=("Segoe UI", 10, "bold")).pack(side="left")

        self.port_var = tk.StringVar()
        self.port_combo = ttk.Combobox(top, textvariable=self.port_var, width=18, state="readonly")
        self.port_combo.pack(side="left", padx=(6, 6))

        tk.Button(
            top, text="Refresh", command=self._refresh_ports,
            bg="#263140", fg=fg, activebackground="#334155", activeforeground=fg,
            relief="flat", padx=8, pady=2, takefocus=0,
        ).pack(side="left", padx=(0, 6))

        self.conn_btn = tk.Button(
            top, text="Connect", command=self._toggle_connect,
            bg="#0e7490", fg=fg, activebackground="#0891b2", activeforeground=fg,
            relief="flat", padx=10, pady=2, font=("Segoe UI", 9, "bold"), takefocus=0,
        )
        self.conn_btn.pack(side="left", padx=(0, 10))

        self.status_lbl = tk.Label(
            top,
            text="TEST MODE" if self.test_mode else "DISCONNECTED",
            bg="#334155",
            fg="#fbbf24" if self.test_mode else "#f87171",
            font=("Consolas", 9, "bold"),
            padx=8,
            pady=3,
        )
        self.status_lbl.pack(side="right")

        # Hint banner
        tk.Label(
            self.root,
            text="Keep this window focused to send live keyboard input to your Zybo Z7-10.",
            bg=bg,
            fg="#38bdf8",
            font=("Segoe UI", 9),
            pady=8,
        ).pack(fill="x")

        # Key grid (4x4)
        grid_frame = tk.Frame(self.root, bg=bg, padx=14, pady=4)
        grid_frame.pack(fill="both", expand=True)
        for c in range(4):
            grid_frame.columnconfigure(c, weight=1, uniform="col")
        for r in range(4):
            grid_frame.rowconfigure(r, weight=1, uniform="row")

        for idx, (label, bit) in enumerate(KEY_BADGES):
            r, c = divmod(idx, 4)
            lbl = tk.Label(
                grid_frame,
                text=label,
                bg="#1e293b",
                fg=sub,
                font=("Consolas", 10, "bold"),
                relief="flat",
                bd=1,
                padx=6,
                pady=8,
            )
            lbl.grid(row=r, column=c, sticky="nsew", padx=4, pady=4)
            self.badge_widgets[bit] = lbl

        # Mask readout + per-game cheat sheet
        footer = tk.Frame(self.root, bg=panel, padx=12, pady=8)
        footer.pack(fill="x", side="bottom")

        self.mask_lbl = tk.Label(
            footer,
            text="Mask: 0x0000   Packet: AA 00 00 AA",
            bg=panel,
            fg="#a5f3fc",
            font=("Consolas", 9),
            anchor="w",
        )
        self.mask_lbl.pack(fill="x")

        controls_text = (
            "GUI: A/D or Arrows = Select, Enter/Space = Launch   |   "
            "DOOM: WASD/Arrows, Q/E Strafe, Ctrl/F Fire, Space Use, Shift Run, Tab Map, Esc Menu\n"
            "Raycast: WASD/Arrows, Q/E Strafe, R Reset   |   "
            "Pong: W/S or Up/Down, R Reset   |   "
            "Mandelbrot: WASD Pan, Space/Y Zoom In, Q/N Zoom Out   |   "
            "Backspace: Home"
        )
        tk.Label(
            footer,
            text=controls_text,
            bg=panel,
            fg=sub,
            font=("Segoe UI", 8),
            justify="left",
            anchor="w",
        ).pack(fill="x", pady=(4, 0))

    def _refresh_ports(self, select_port: str | None = None) -> None:
        ports = list_serial_ports()
        names = [p[0] for p in ports]
        self.port_combo["values"] = names
        if select_port and select_port in names:
            self.port_var.set(select_port)
        elif select_port:
            self.port_combo["values"] = [select_port, *names]
            self.port_var.set(select_port)
        elif names:
            # Prefer a USB/FTDI/VCP port if multiple COM ports exist
            preferred = next(
                (p[0] for p in ports if any(k in p[1].upper() for k in ("USB", "FTDI", "VCP", "DIGILENT", "UART"))),
                names[-1],
            )
            self.port_var.set(preferred)
        else:
            self.port_var.set("")

    def _toggle_connect(self) -> None:
        if self.ser is not None:
            self._disconnect()
        else:
            self._connect()

    def _connect(self) -> None:
        port = self.port_var.get().strip()
        if not port:
            self._set_status("NO COM PORT", "#f87171")
            return
        try:
            self.ser = open_serial(port, self.baud)
            self.zybo_ack = False
            self.conn_btn.configure(text="Disconnect", bg="#991b1b", activebackground="#b91c1c")
            self._set_status(f"OPEN ({port})", "#fbbf24")
            self._send_mask(force=True)
            self._send_ping()
            self.root.focus_force()
        except Exception as exc:
            self.ser = None
            self._set_status(f"ERR: {exc}", "#f87171")

    def _disconnect(self) -> None:
        if self.ser is not None:
            try:
                self.ser.write(encode_packet(0))
            except Exception:
                pass
            try:
                self.ser.close()
            except Exception:
                pass
            self.ser = None
        self.zybo_ack = False
        self.conn_btn.configure(text="Connect", bg="#0e7490", activebackground="#0891b2")
        self._set_status("DISCONNECTED", "#f87171")

    def _set_status(self, text: str, color: str) -> None:
        self.status_lbl.configure(text=text, fg=color)

    def _recompute_mask(self) -> None:
        mask = 0
        for bit in self.pressed_by_keycode.values():
            mask |= bit
        self.current_mask = mask
        self._update_badges()
        self._send_mask(force=False)

    def _update_badges(self) -> None:
        for bit, lbl in self.badge_widgets.items():
            if self.current_mask & bit:
                lbl.configure(bg="#0284c7", fg="#ffffff")
            else:
                lbl.configure(bg="#1e293b", fg="#8b949e")
        pkt = encode_packet(self.current_mask)
        pkt_hex = " ".join(f"{b:02X}" for b in pkt)
        self.mask_lbl.configure(text=f"Mask: 0x{self.current_mask:04X}   Packet: {pkt_hex}")

    def _send_mask(self, force: bool = False) -> None:
        if not force and self.current_mask == self.last_sent_mask:
            return
        self.last_sent_mask = self.current_mask
        if self.ser is None:
            return
        try:
            self.ser.write(encode_packet(self.current_mask))
        except Exception as exc:
            self._disconnect()
            self._set_status(f"LOST: {exc}", "#f87171")

    def _send_ping(self) -> None:
        if self.ser is None:
            return
        try:
            rx = self.ser.read_available(64)
            if b"K" in rx or b"ATAEGINA_KBD_READY" in rx:
                self.zybo_ack = True
                self._set_status(f"ZYBO READY ({self.port_var.get()})", "#4ade80")
            self.ser.write(bytes((PKT_PING,)))
        except Exception:
            pass

    def _tick_keepalive(self) -> None:
        if self.ser is not None:
            self._send_mask(force=True)
            try:
                rx = self.ser.read_available(64)
                if b"K" in rx or b"ATAEGINA_KBD_READY" in rx:
                    self.zybo_ack = True
                    self._set_status(f"ZYBO READY ({self.port_var.get()})", "#4ade80")
            except Exception:
                pass
        self.root.after(200, self._tick_keepalive)

    def _tick_ping(self) -> None:
        if self.ser is not None:
            self._send_ping()
        self.root.after(1500, self._tick_ping)

    def _on_key_press(self, event: tk.Event) -> str | None:
        sym = (event.keysym or "").lower()
        bit = KEYSYM_TO_BIT.get(sym)
        if bit is not None:
            self.pressed_by_keycode[event.keycode] = bit
            self._recompute_mask()
            # Prevent Tab / Space / Alt / Return from moving focus to combobox/buttons
            return "break"
        return None

    def _on_key_release(self, event: tk.Event) -> str | None:
        if event.keycode in self.pressed_by_keycode:
            del self.pressed_by_keycode[event.keycode]
            self._recompute_mask()
            return "break"
        sym = (event.keysym or "").lower()
        bit = KEYSYM_TO_BIT.get(sym)
        if bit is not None:
            # Fallback cleanup in case keycode differed
            stale = [kc for kc, b in self.pressed_by_keycode.items() if b == bit]
            for kc in stale:
                del self.pressed_by_keycode[kc]
            self._recompute_mask()
            return "break"
        return None

    def _on_focus_out(self, _event: tk.Event) -> None:
        if self.pressed_by_keycode:
            self.pressed_by_keycode.clear()
            self._recompute_mask()

    def _on_close(self) -> None:
        self.pressed_by_keycode.clear()
        self.current_mask = 0
        self._disconnect()
        self.root.destroy()


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Stream laptop keyboard controls to the Zybo Z7-10 over USB-UART."
    )
    parser.add_argument("--port", default=None, help="Serial COM port (e.g. COM4). Auto-detected if omitted.")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200).")
    parser.add_argument("--list", action="store_true", help="List detected COM ports and exit.")
    parser.add_argument("--test", action="store_true", help="Run UI without connecting to a serial port.")
    args = parser.parse_args()

    if args.list:
        ports = list_serial_ports()
        if not ports:
            print("No COM ports detected.")
        else:
            for dev, desc in ports:
                print(f"  {dev:8s}  {desc}")
        return

    root = tk.Tk()
    KeyboardBridgeApp(root, initial_port=args.port, baud=args.baud, test_mode=args.test)
    root.mainloop()


if __name__ == "__main__":
    main()
