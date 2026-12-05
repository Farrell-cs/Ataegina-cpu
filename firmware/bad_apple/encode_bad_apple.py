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
BAPP_AUDIO_MAGIC = 0x31414142  # "BAA1"
AUDIO_SAMPLE_RATE = 48014
AUDIO_FMT_IMA_ADPCM = 1
AUDIO_FMT_S16_STEREO = 3
MAX_SAFE_BAPP_BYTES = 64 * 1024 * 1024  # 0x19000000..0x1CFFFFFF (64 MB loader limit in BOOT.BIN)
FFMPEG = r"C:\ffmpeg\bin\ffmpeg.exe"

IMA_INDEX_TABLE = (-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8)
IMA_STEP_TABLE = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
)


def encode_ima_adpcm(pcm_s16le: bytes) -> tuple[bytes, int]:
    """Encode mono s16le PCM into standard 4-bit IMA-ADPCM (low nibble first)."""
    num_samples = len(pcm_s16le) // 2
    if num_samples == 0:
        return b"", 0

    samples = struct.unpack(f"<{num_samples}h", pcm_s16le[: num_samples * 2])
    out = bytearray()
    predictor = 0
    index = 0
    packed_byte = 0
    have_low = False

    for s in samples:
        step = IMA_STEP_TABLE[index]
        diff = s - predictor
        nibble = 0
        if diff < 0:
            nibble = 8
            diff = -diff

        vpdiff = step >> 3
        if diff >= step:
            nibble |= 4
            diff -= step
            vpdiff += step
        step >>= 1
        if diff >= step:
            nibble |= 2
            diff -= step
            vpdiff += step
        step >>= 1
        if diff >= step:
            nibble |= 1
            vpdiff += step

        if nibble & 8:
            predictor -= vpdiff
        else:
            predictor += vpdiff

        if predictor > 32767:
            predictor = 32767
        elif predictor < -32768:
            predictor = -32768

        index += IMA_INDEX_TABLE[nibble]
        if index < 0:
            index = 0
        elif index > 88:
            index = 88

        if not have_low:
            packed_byte = nibble & 0x0F
            have_low = True
        else:
            out.append(packed_byte | ((nibble & 0x0F) << 4))
            have_low = False

    if have_low:
        out.append(packed_byte)

    return bytes(out), num_samples


def extract_audio_s16_stereo(input_mp4: Path) -> tuple[bytes, int]:
    """Extract full-length lossless 16-bit stereo PCM at native 48,014 Hz."""
    cmd = [
        FFMPEG,
        "-v", "error",
        "-i", str(input_mp4),
        "-vn",
        "-ac", "2",
        "-ar", str(AUDIO_SAMPLE_RATE),
        "-f", "s16le",
        "pipe:1",
    ]
    try:
        res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    except OSError:
        return b"", 0
    if res.returncode != 0 or len(res.stdout) < 4:
        return b"", 0
    num_frames = len(res.stdout) // 4
    return res.stdout[: num_frames * 4], num_frames


def encode_video(input_mp4: Path, output_bin: Path, audio_src: Path | None = None):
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

        # Quantize to 4-level anti-aliased grayscale (0=black, 1=dark gray, 2=light gray, 3=white)
        cur = bytes(b >> 6 for b in raw)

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
                limit = min(i + 32, NUM_PIXELS)
                while i + run < limit and cur[i + run] == val and cur[i + run] != prev[i + run]:
                    run += 1
                # 0x80..0x9F=black, 0xA0..0xBF=dark gray, 0xC0..0xDF=light gray, 0xE0..0xFF=white (1..32 px)
                out.append(0x80 | (val << 5) | (run - 1))
                i += run

        prev[:] = cur
        num_frames += 1
        if num_frames % 500 == 0:
            print(f"Encoded {num_frames} frames ({len(out) / 1024:.1f} KB)...")

    proc.wait()
    if proc.returncode != 0 or num_frames == 0:
        sys.exit(f"ffmpeg failed with code {proc.returncode}, frames={num_frames}")

    pcm_bytes, num_audio_samples = extract_audio_s16_stereo(audio_src or input_mp4)
    audio_offset = 0
    payload = bytearray(out)

    if num_audio_samples > 0:
        while (16 + len(payload)) & 3:
            payload.append(0)
        audio_offset = 16 + len(payload)
        audio_hdr = struct.pack(
            "<IIII",
            BAPP_AUDIO_MAGIC,
            AUDIO_SAMPLE_RATE,
            num_audio_samples,
            AUDIO_FMT_S16_STEREO,
        )
        payload.extend(audio_hdr)
        payload.extend(pcm_bytes)

    header = struct.pack("<IIII", BAPP_MAGIC, num_frames, FRAME_MS, audio_offset)
    total_bytes = len(header) + len(payload)
    output_bin.write_bytes(header + payload)

    if total_bytes > MAX_SAFE_BAPP_BYTES:
        print(
            f"[WARNING] Output ({total_bytes / (1024 * 1024):.2f} MB) exceeds 64 MB slot "
            "(0x19000000..0x1CFFFFFF)!"
        )
    audio_desc = (
        f" + Lossless 16-bit Stereo PCM {AUDIO_SAMPLE_RATE}Hz ({len(pcm_bytes) / (1024 * 1024):.2f} MB)"
        if audio_offset
        else " (video only, no audio stream)"
    )
    print(
        f"SUCCESS: Encoded {num_frames} frames ({num_frames / FPS:.1f}s){audio_desc} -> "
        f"{output_bin} ({total_bytes / (1024 * 1024):.2f} MB)"
    )


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit("Usage: python encode_bad_apple.py <input.mp4> <output.bin> [audio.mp3]")
    audio_arg = Path(sys.argv[3]) if len(sys.argv) >= 4 else None
    encode_video(Path(sys.argv[1]), Path(sys.argv[2]), audio_arg)
