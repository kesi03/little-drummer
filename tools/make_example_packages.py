"""Re-create LITTLE DRUMMER example MIDI packages from a folder of genre MIDI files.

Each genre folder contains A.mid … P.mid. The generator writes one stored ZIP per
genre to examples/packages, with a manifest mapping those 16 files to pad1…pad16.
The MIDI bytes are copied verbatim; the ZIP is deterministic.

    python tools/make_example_packages.py --clean
    python tools/make_example_packages.py --source D:\\path\\to\\midi --out D:\\packages
"""

from __future__ import annotations

import argparse
import json
import zipfile
from pathlib import Path

LETTERS = "ABCDEFGHIJKLMNOP"
FIXED_TIMESTAMP = (1980, 1, 1, 0, 0, 0)
DEFAULT_SOURCE = Path(r"C:\Users\keste\Documents\midi")


def parse_args() -> argparse.Namespace:
    root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--source",
        type=Path,
        default=DEFAULT_SOURCE,
        help="folder with one subfolder per genre, each holding A.mid … P.mid",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=root / "examples" / "packages",
        help="output directory for the genre ZIPs",
    )
    parser.add_argument(
        "--clean",
        action="store_true",
        help="delete old *.zip files in the output directory before writing",
    )
    return parser.parse_args()


def fixed_info(name: str) -> zipfile.ZipInfo:
    """A deterministic, uncompressed ZIP entry with the minimum DOS date."""
    info = zipfile.ZipInfo(name, date_time=FIXED_TIMESTAMP)
    info.compress_type = zipfile.ZIP_STORED
    return info


def write_genre_pack(output: Path, genre: str, sources: list[Path]) -> None:
    pads = {f"pad{pad}": f"{genre}-{letter}.mid"
            for pad, letter in enumerate(LETTERS, start=1)}
    manifest = {"type": "midi", "name": genre, "genre": genre, "pads": pads}
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_STORED) as zf:
        zf.writestr(fixed_info("manifest.json"),
                    (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode("utf-8"))
        for pad, (letter, source) in enumerate(zip(LETTERS, sources), start=1):
            zf.writestr(fixed_info(pads[f"pad{pad}"]), source.read_bytes())


def main() -> None:
    args = parse_args()
    source_dir = args.source.expanduser().resolve()
    output_dir = args.out.expanduser().resolve()
    output_dir.mkdir(parents=True, exist_ok=True)

    if args.clean:
        for old in output_dir.glob("*.zip"):
            old.unlink()

    genres: list[tuple[str, list[Path]]] = []
    for genre_dir in sorted(p for p in source_dir.iterdir() if p.is_dir()):
        sources = [genre_dir / f"{letter}.mid" for letter in LETTERS]
        missing = [str(p) for p in sources if not p.is_file()]
        if missing:
            raise FileNotFoundError("missing variation file(s): " + ", ".join(missing))
        genres.append((genre_dir.name, sources))

    for genre, sources in genres:
        write_genre_pack(output_dir / f"{genre}.zip", genre, sources)

    print(f"Genres: {len(genres)}")
    print(f"Zips written: {len(genres)}")
    print(f"Output: {output_dir}")


if __name__ == "__main__":
    main()
