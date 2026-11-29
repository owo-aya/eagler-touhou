"""Encode TH18's retail music using thdat and a system or host-provided FFmpeg."""
import argparse
import shutil
import struct
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory


def encode(game_dir, output, thdat):
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg is None:
        from imageio_ffmpeg import get_ffmpeg_exe
        ffmpeg = get_ffmpeg_exe()
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output) as temporary:
        # TH18 uses the TH14 archive cipher and layout (resources/dat.cpp).
        subprocess.run([thdat, "-x", "14", game_dir / "th18.dat", "thbgm.fmt"],
                       cwd=temporary, check=True)
        table = (Path(temporary) / "thbgm.fmt").read_bytes()
    with (game_dir / "thbgm.dat").open("rb") as archive:
        for index in range(0, len(table) - 51, 52):
            name, offset, _, intro, size, _, channels, rate, _, align = struct.unpack_from(
                "<16sIIIIHHIIH", table, index)
            track = Path(name.partition(b"\0")[0].decode("ascii")).with_suffix(".ogg")
            archive.seek(offset)
            subprocess.run([
                ffmpeg, "-v", "error", "-y", "-f", "s16le", "-ar", str(rate),
                "-ac", str(channels), "-i", "pipe:0", "-c:a", "libvorbis", "-q:a", "4",
                # Stable Ogg stream serials keep repeat builds in the same Launcher package revision.
                "-fflags", "+bitexact", "-serial_offset", str(index // 52 + 1),
                "-metadata", f"LOOPSTART={intro // align}",
                "-metadata", f"LOOPEND={size // align}", output / track,
            ], input=archive.read(size), check=True)
            print(track, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_dir", type=Path, help="directory containing th18.dat and thbgm.dat")
    parser.add_argument("--output", type=Path, help="OGG directory (default: GAME_DIR/bgm-ogg)")
    parser.add_argument("--thdat", type=Path, help="path to thdat (default: use PATH)")
    args = parser.parse_args()
    game_dir = args.game_dir.resolve()
    encode(game_dir, args.output.resolve() if args.output else game_dir / "bgm-ogg",
           args.thdat.resolve() if args.thdat else "thdat")
