"""Decode the supplied DualSense asset for the PS5 and host builds."""
from pathlib import Path
import shutil
import subprocess


def prepare():
    source = Path("assets/dualsense.avif")
    target = Path("build/art/dualsense_rgb.h")
    if target.exists() and target.stat().st_mtime_ns >= max(
            p.stat().st_mtime_ns for p in (source, Path(__file__))):
        return target
    decoder = shutil.which("ffmpeg") or shutil.which("ffmpeg.exe")
    if not decoder:
        raise SystemExit("Install FFmpeg with AVIF support or run tools/embed_controller.py on the build host first.")
    rgb = subprocess.check_output([decoder, "-v", "error", "-nostdin", "-i", str(source),
                                   "-frames:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"])
    if len(rgb) != 1200 * 800 * 3:
        raise SystemExit("Expected the 1200 x 800 DualSense artwork")
    target.parent.mkdir(parents=True, exist_ok=True)
    tmp = target.with_suffix(".part")
    with tmp.open("wb") as f:
        f.write(b"static constexpr unsigned char rgb[] =\n")
        for pos in range(0, len(rgb), 128):
            block = rgb[pos:pos+128].hex(":").replace(":", "\\x")
            f.write(f'"\\x{block}"\n'.encode("ascii"))
        f.write(b";\n")
    tmp.replace(target)
    return target


if __name__ == "__main__":
    prepare()
