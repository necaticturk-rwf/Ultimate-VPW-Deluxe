"""Identify the North American WM2000 retail revision from its header and checksum."""

import argparse
import hashlib
import json
from pathlib import Path

ROM_SIZE = 32 * 1024 * 1024
ROM_SHA1 = "442d417a52ed672ca1a47e7261a5414debb1e27a"


def verify_rom(path: Path) -> dict[str, str | int]:
    with path.open("rb") as rom:
        header = rom.read(64)
        if len(header) != 64 or header[:4] != bytes.fromhex("80371240"):
            raise ValueError("Expected a big-endian Nintendo 64 .z64 ROM.")
        if header[0x3B:0x3F] != b"NWXE" or header[0x3F] != 0:
            raise ValueError("Expected the NWXE North American retail ROM with header revision 0.")
        rom.seek(0, 2)
        if rom.tell() != ROM_SIZE:
            raise ValueError(f"Expected a {ROM_SIZE}-byte ROM.")
        rom.seek(0)
        sha1 = hashlib.file_digest(rom, "sha1").hexdigest()
        if sha1 != ROM_SHA1:
            raise ValueError(f"WM2000 ROM SHA-1 is {sha1}, expected {ROM_SHA1}.")
    return {
        "game": "wwf-wrestlemania-2000",
        "region": "NTSC-U",
        "serial": "NWXE",
        "revision": 0,
        "byte_order": "big-endian",
        "size": ROM_SIZE,
        "sha1": sha1,
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(verify_rom(args.rom), indent=2))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
