"""Assemble the three repository build inputs and verify the result."""

import argparse
import hashlib
from pathlib import Path
import shutil
import sys
import tempfile

# Use the same expected checksum as the release package scanner.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from release_scan import ROM_SHA1


def assemble(source: Path, output: Path) -> None:
    parts = []
    for number in range(1, 4):
        name = f"vpw64deluxe.z64.part{number:02d}"
        matches = [path for path in source.rglob(name) if path.is_file() and not path.is_symlink()]
        if len(matches) != 1:
            raise ValueError(f"Expected one {name} in the selected ROM ref, found {len(matches)}.")
        parts.append(matches[0])

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        staged = Path(scratch) / output.name
        with staged.open("wb") as combined:
            for part in parts:
                with part.open("rb") as stream:
                    shutil.copyfileobj(stream, combined)
        with staged.open("rb") as combined:
            actual = hashlib.file_digest(combined, "sha1").hexdigest()
        if actual != ROM_SHA1:
            raise ValueError(f"Assembled ROM SHA-1 is {actual}, expected {ROM_SHA1}.")
        staged.replace(output)
    print(f"Verified assembled ROM SHA-1 {actual}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        assemble(args.source, args.output)
    except (OSError, ValueError) as error:
        print(f"::error title=ROM assembly failed::{error}")
        sys.exit(1)
