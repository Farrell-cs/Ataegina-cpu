import struct
import subprocess
import sys
from pathlib import Path

WIDTH = 320
HEIGHT = 180
NUM_PIXELS = WIDTH * HEIGHT
FPS = 30
FRAME_MS = 33
BAPP_MAGIC = 0x42415050
FFMPEG = r"C:\ffmpeg\bin\ffmpeg.exe"


def encode_video(input_mp4: Path, output_bin: Path):
    cmd = [
        FFMPEG,
        "-v", "error",
        "-i", str(input_mp4),
        "-vf", f"fps={FPS},scale={WIDTH}:{HEIGHT}:force_original_aspect_ratio=decrease,pad={WIDTH}:{HEIGHT}:(ow-iw)/2:(oh-ih)/2:black,format=gray",
        "-f", "rawvideo",
        "-pix_fmt", "gray",
        "pipe:1",
    ]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE)

    prev = bytearray(NUM_PIXELS)
    out = bytearray()
    num_frames = 0

    while True:
        raw = proc.stdout.read(NUM_PIXELS)
        if len(raw) < NUM_PIXELS:
            break

        # Threshold to 1-bit (0 or 1)
        cur = bytes(1 if b >= 128 else 0 for b in raw)

        i = 0
        while i < NUM_PIXELS:
            if cur[i] == prev[i]:
                run = 1
                limit = min(i + 128, NUM_PIXELS)
                while i + run < limit and cur[i + run] == prev[i + run]:
                    run += 1
                out.append(run - 1)  # 0x00..0x7F = skip 1..128
                i += run
            else:
                val = cur[i]
                run = 1
                limit = min(i + 64, NUM_PIXELS)
                while i + run < limit and cur[i + run] == val and cur[i + run] != prev[i + run]:
                    run += 1
                base = 0xC0 if val else 0x80
                out.append(base | (run - 1))  # 0x80..0xBF black, 0xC0..0xFF white
                i += run

        prev[:] = cur
        num_frames += 1
        if num_frames % 500 == 0:
            print(f"Encoded {num_frames} frames ({len(out) / 1024:.1f} KB)...")

    proc.wait()
    if proc.returncode != 0 or num_frames == 0:
        sys.exit(f"ffmpeg failed with code {proc.returncode}, frames={num_frames}")

    header = struct.pack("<IIII", BAPP_MAGIC, num_frames, FRAME_MS, 0)
    output_bin.write_bytes(header + out)
    print(f"SUCCESS: Encoded {num_frames} frames ({num_frames / FPS:.1f}s) -> {output_bin} ({(len(header) + len(out)) / (1024 * 1024):.2f} MB)")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit("Usage: python encode_bad_apple.py <input.mp4> <output.bin>")
    encode_video(Path(sys.argv[1]), Path(sys.argv[2]))
