"""Download the private ROM release and verify it before starting the build."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from release_scan import ROM_SHA1

ROM_TAG = "rom-v1"


def download_rom(output: Path, wm2000: bool = False) -> None:
    repository = os.environ.get("VPW64DELUXE_ROM_REPOSITORY", "")
    if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repository):
        raise ValueError("Set VPW64DELUXE_ROM_REPOSITORY to the ROM repository's OWNER/REPO.")
    if os.environ.get("GITHUB_ACTIONS") == "true" and not os.environ.get("GH_TOKEN"):
        raise ValueError("Set VPW64DELUXE_ROM_TOKEN with Contents read access to the private ROM repository.")

    output.parent.mkdir(parents=True, exist_ok=True)
    tag = "wm2000-v1" if wm2000 else ROM_TAG
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        staged = Path(scratch) / output.name
        result = subprocess.run(
            ["gh", "release", "download", tag, "--repo", repository,
             "--pattern", "*.z64", "--output", str(staged)],
            capture_output=True,
            text=True,
            errors="replace",
            timeout=300,
        )
        if result.returncode != 0:
            # The client can include a signed download URL in its error output.
            status = re.search(r"\bHTTP [45][0-9]{2}\b", result.stderr)
            detail = status.group() if status else f"gh exit {result.returncode}"
            raise ValueError(f"Could not read ROM release {tag} ({detail}). "
                             "Check Contents read access and the release asset.")

        if wm2000:
            verifier = Path(__file__).resolve().parents[1] / "verify-wm2000-rom.py"
            if subprocess.run([sys.executable, "-B", str(verifier), str(staged)]).returncode:
                raise ValueError("The WM2000 roster test input failed ROM verification.")
        else:
            with staged.open("rb") as rom:
                actual = hashlib.file_digest(rom, "sha1").hexdigest()
            if actual != ROM_SHA1:
                raise ValueError(f"ROM SHA-1 is {actual}, expected {ROM_SHA1}.")
            print(f"Verified {tag} ROM SHA-1 {actual}")
        staged.replace(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--wm2000", action="store_true", help="download the WM2000 roster test input")
    args = parser.parse_args()
    try:
        download_rom(args.output, args.wm2000)
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        print(f"::error title=ROM release download failed::{error}")
        sys.exit(1)
