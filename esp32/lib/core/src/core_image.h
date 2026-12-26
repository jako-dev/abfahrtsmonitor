#pragma once
// What the first bytes of a firmware image say about the hardware it was
// built for — pure, unit tested on the host.
//
// The firmware exists for more than one board, and an image for one of them
// must never be installed on another: it would start with the wrong pins on
// the wrong chip. Every way an image can reach the device therefore looks at
// the image itself before anything is made bootable.
//
// An ESP32 application image begins with a fixed layout (ESP-IDF, "App Image
// Format"):
//
//   0x000  image header, 24 bytes: magic 0xE9, chip ID at bytes 12 and 13
//   0x018  header of the first segment, 8 bytes
//   0x020  application description (esp_app_desc_t), 256 bytes,
//          starting with the magic word 0xABCD5432
//   0x120  whatever the application placed in the linker section
//          ".rodata_custom_desc" — here: a BoardMarker (see src/main.cpp)
//
// All multi-byte values are little endian.

#include <stddef.h>
#include <stdint.h>

namespace core {

// The marker every build of this firmware carries at image offset 0x120.
struct BoardMarker {
    char magic[8];   // kBoardMarkerMagic, not NUL-terminated
    char board[24];  // board ID, NUL-terminated and NUL-padded
};

// Initialiser for BoardMarker::magic.
#define CORE_BOARD_MARKER_MAGIC {'A', 'F', 'M', 'B', 'O', 'A', 'R', 'D'}

const size_t kImageBoardMarkerOffset = 0x120;
// How much of an image checkImageHead() needs to see.
const size_t kImageHeadSize = kImageBoardMarkerOffset + sizeof(BoardMarker);

// A board ID as this project uses it in file names, in the release manifest
// and in the marker: 1 to 23 characters out of a-z, 0-9 and '-', starting
// with a letter or digit.
bool isValidBoardId(const char* id);

enum ImageVerdict {
    IMAGE_OK,
    // Not an application image of this firmware: too short, wrong magic, or
    // no board marker (which also means: built before boards were told apart,
    // or another project's firmware altogether).
    IMAGE_NOT_FIRMWARE,
    // An image of this firmware, but for another chip or another board.
    IMAGE_WRONG_BOARD,
};

// Judge an image by its first `length` bytes. `chipId` is the chip this
// device has (CONFIG_IDF_FIRMWARE_CHIP_ID), `boardId` the board it is.
// Anything shorter than kImageHeadSize is IMAGE_NOT_FIRMWARE.
ImageVerdict checkImageHead(const uint8_t* head, size_t length, uint16_t chipId, const char* boardId);

// The board ID an image names, for telling the user which board a refused
// file was built for. False (and an empty string) if the image has no valid
// marker. `outSize` should be at least sizeof(BoardMarker::board).
bool imageBoardId(const uint8_t* head, size_t length, char* out, size_t outSize);

// Collects the head of an image that arrives in pieces of any size, so that
// it can be judged before the first byte is written anywhere.
struct ImageHead {
    uint8_t bytes[kImageHeadSize];
    size_t length = 0;

    void reset() { length = 0; }
    bool complete() const { return length == kImageHeadSize; }
    // Takes what is still missing from `data` and returns how many bytes of
    // it that was (0 once complete).
    size_t feed(const uint8_t* data, size_t len);
};

}  // namespace core
