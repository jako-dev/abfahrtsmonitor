#include "core_image.h"

#include <string.h>

namespace core {

static_assert(sizeof(BoardMarker) == 32, "the marker's size is part of the image format");

static const uint8_t kImageMagic = 0xE9;
static const size_t kChipIdOffset = 12;
static const size_t kAppDescOffset = 0x20;
static const uint8_t kAppDescMagic[4] = {0x32, 0x54, 0xCD, 0xAB};  // 0xABCD5432
static const char kBoardMarkerMagic[8] = CORE_BOARD_MARKER_MAGIC;

bool isValidBoardId(const char* id) {
    if (!id) return false;
    size_t len = strlen(id);
    if (len == 0 || len >= sizeof(BoardMarker::board)) return false;
    if (id[0] == '-') return false;
    for (size_t i = 0; i < len; i++) {
        char c = id[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok) return false;
    }
    return true;
}

// The marker's board field as a string, or nullptr if the head does not hold
// an application image of this firmware. The field counts only if it is a
// valid ID followed by nothing but NUL bytes.
static const char* markedBoard(const uint8_t* head, size_t length) {
    if (!head || length < kImageHeadSize) return nullptr;
    if (head[0] != kImageMagic) return nullptr;
    if (memcmp(head + kAppDescOffset, kAppDescMagic, sizeof(kAppDescMagic)) != 0) return nullptr;
    const uint8_t* marker = head + kImageBoardMarkerOffset;
    if (memcmp(marker, kBoardMarkerMagic, sizeof(kBoardMarkerMagic)) != 0) return nullptr;
    const char* board = (const char*)marker + sizeof(kBoardMarkerMagic);
    const size_t fieldSize = sizeof(BoardMarker::board);
    size_t len = 0;
    while (len < fieldSize && board[len] != '\0') len++;
    if (len == fieldSize) return nullptr;  // not terminated
    for (size_t i = len; i < fieldSize; i++) {
        if (board[i] != '\0') return nullptr;
    }
    return isValidBoardId(board) ? board : nullptr;
}

ImageVerdict checkImageHead(const uint8_t* head, size_t length, uint16_t chipId, const char* boardId) {
    const char* board = markedBoard(head, length);
    if (!board) return IMAGE_NOT_FIRMWARE;
    if (!isValidBoardId(boardId)) return IMAGE_WRONG_BOARD;  // a device that cannot name itself accepts nothing
    uint16_t imageChip = (uint16_t)(head[kChipIdOffset] | (head[kChipIdOffset + 1] << 8));
    if (imageChip != chipId) return IMAGE_WRONG_BOARD;
    if (strcmp(board, boardId) != 0) return IMAGE_WRONG_BOARD;
    return IMAGE_OK;
}

bool imageBoardId(const uint8_t* head, size_t length, char* out, size_t outSize) {
    if (out && outSize > 0) out[0] = '\0';
    const char* board = markedBoard(head, length);
    if (!board || !out || strlen(board) >= outSize) return false;
    strcpy(out, board);
    return true;
}

size_t ImageHead::feed(const uint8_t* data, size_t len) {
    if (!data) return 0;
    size_t take = kImageHeadSize - length;
    if (take > len) take = len;
    memcpy(bytes + length, data, take);
    length += take;
    return take;
}

}  // namespace core
