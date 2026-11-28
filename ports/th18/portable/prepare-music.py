"""Encode TH18's local music for the Web runtime. Requires thdat and ffmpeg on PATH."""
import argparse
import struct
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory


def encode(game_dir):
    output = game_dir / "bgm-ogg"
    output.mkdir(exist_ok=True)
    with TemporaryDirectory(dir=output) as temporary:
        # TH18 uses the TH14 archive cipher and layout (resources/dat.cpp).
        subprocess.run(["thdat", "-x", "14", game_dir / "th18.dat", "thbgm.fmt"],
                       cwd=temporary, check=True)
        table = (Path(temporary) / "thbgm.fmt").read_bytes()
    with (game_dir / "thbgm.dat").open("rb") as archive:
        for index in range(0, len(table) - 51, 52):
            name, offset, _, intro, size, _, channels, rate, _, align = struct.unpack_from(
                "<16sIIIIHHIIH", table, index)
            track = Path(name.partition(b"\0")[0].decode("ascii")).with_suffix(".ogg")
            archive.seek(offset)
            subprocess.run([
                "ffmpeg", "-v", "error", "-y", "-f", "s16le", "-ar", str(rate),
                "-ac", str(channels), "-i", "pipe:0", "-c:a", "libvorbis", "-q:a", "4",
                "-metadata", f"LOOPSTART={intro // align}",
                "-metadata", f"LOOPEND={size // align}", output / track,
            ], input=archive.read(size), check=True)
            print(track, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_dir", type=Path, help="directory containing th18.dat and thbgm.dat")
    encode(parser.parse_args().game_dir.resolve())
