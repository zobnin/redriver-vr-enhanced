#!/usr/bin/env python3
"""Import Undercover, driving games and cities from the US PlayStation Driver disc."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

root = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("disc", type=Path, help="Driver data track as ISO, BIN or single-track ZIP")
    parser.add_argument("--data", type=Path, default=root / "data")
    parser.add_argument("--donor", type=Path, help="Driver 2 disc 1 or its daytime CHICAGO.LEV")
    parser.add_argument("--importer", type=Path, default=root / "build/driver1-import")
    args = parser.parse_args()
    if not args.importer.is_file():
        parser.error("build the local importer with cmake --build build --target driver1-import")

    def run(image):
        subprocess.run([args.importer.resolve(), image, args.data, *([args.donor] if args.donor else [])], check=True)

    if args.disc.suffix.lower() != ".zip":
        run(args.disc)
        return
    with zipfile.ZipFile(args.disc) as archive, tempfile.TemporaryDirectory() as work:
        tracks = [f for f in archive.infolist() if Path(f.filename).suffix.lower() in (".iso", ".bin")]
        if len(tracks) != 1:
            parser.error("select the data track BIN or ISO from the archive")
        dest = Path(work) / "disc.bin"
        with archive.open(tracks[0]) as src, dest.open("wb") as out:
            shutil.copyfileobj(src, out, 1024 * 1024)
        run(dest)


if __name__ == "__main__":
    try:
        main()
    except (OSError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error))
