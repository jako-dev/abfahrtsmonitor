#!/usr/bin/env python3
"""Check that a built firmware image names the board it was built for.

    check_image_board.py IMAGE BOARD_ID CHIP

Every device refuses an image that does not carry its own board ID at a fixed
place (esp32/lib/core/src/core_image.h). That place is where the linker puts
the section ".rodata_custom_desc", directly behind the application
description. If a toolchain or SDK update ever moved it, the devices would
refuse every release from then on, so the release workflow runs this script
on each image it builds and fails rather than publish one of those.

CHIP is the chip the board carries: esp32 or esp32s3.
Exit code 0 if the image is right, 1 with the reason otherwise.
"""
import re
import sys

# Must match esp32/lib/core/src/core_image.h and core_image.cpp.
IMAGE_MAGIC = 0xE9
CHIP_ID_OFFSET = 12
APP_DESC_OFFSET = 0x20
APP_DESC_MAGIC = bytes([0x32, 0x54, 0xCD, 0xAB])
MARKER_OFFSET = 0x120
MARKER_MAGIC = b"AFMBOARD"
MARKER_BOARD_SIZE = 24
# A board ID as the devices accept it (core::isValidBoardId): a device takes
# an ID outside this for no marker at all.
BOARD_ID = re.compile(r"[a-z0-9][a-z0-9-]*")

# esp_chip_id_t in ESP-IDF (components/bootloader_support/include/esp_app_format.h)
CHIP_IDS = {"esp32": 0x0000, "esp32s3": 0x0009}


def check(image: bytes, board: str, chip: str) -> str:
    """Return an empty string if the image is right, the reason otherwise."""
    if chip not in CHIP_IDS:
        return f"unknown chip '{chip}' (known: {', '.join(sorted(CHIP_IDS))})"
    head_size = MARKER_OFFSET + len(MARKER_MAGIC) + MARKER_BOARD_SIZE
    if len(image) < head_size:
        return f"only {len(image)} bytes, an image has at least {head_size}"
    if image[0] != IMAGE_MAGIC:
        return f"starts with 0x{image[0]:02X}, an application image starts with 0xE9"
    chip_id = int.from_bytes(image[CHIP_ID_OFFSET:CHIP_ID_OFFSET + 2], "little")
    if chip_id != CHIP_IDS[chip]:
        return f"chip ID in the image header is 0x{chip_id:04X}, expected 0x{CHIP_IDS[chip]:04X} ({chip})"
    if image[APP_DESC_OFFSET:APP_DESC_OFFSET + 4] != APP_DESC_MAGIC:
        return "no application description at offset 0x20"
    marker = image[MARKER_OFFSET:MARKER_OFFSET + len(MARKER_MAGIC)]
    if marker != MARKER_MAGIC:
        return f"no board marker at offset 0x{MARKER_OFFSET:X} (found {marker!r})"
    field = image[MARKER_OFFSET + len(MARKER_MAGIC):head_size]
    name, _, padding = field.partition(b"\0")
    if len(name) == MARKER_BOARD_SIZE or padding.strip(b"\0"):
        return f"the board field of the marker is not NUL-terminated and NUL-padded: {field!r}"
    if name.decode("ascii", "replace") != board:
        return f"the image is marked for board '{name.decode('ascii', 'replace')}', expected '{board}'"
    if not BOARD_ID.fullmatch(board):
        return f"'{board}' is not a board ID the devices accept (a-z, 0-9 and '-', not starting with '-')"
    return ""


def main() -> int:
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    path, board, chip = sys.argv[1:]
    with open(path, "rb") as f:
        image = f.read(4096)
    reason = check(image, board, chip)
    if reason:
        print(f"{path}: {reason}", file=sys.stderr)
        return 1
    print(f"{path}: {chip} image for board '{board}'")
    return 0


if __name__ == "__main__":
    sys.exit(main())
