#include "display_qr.h"

#include <stdlib.h>
#include <string.h>

namespace display {

namespace {

struct Version {
    int size;
    int dataBytes;
    int checkBytes;
    int alignment;  // centre of the alignment pattern, 0: none
};
// Versions 1 to 3 with error correction level L (ISO/IEC 18004, tables 7, 9
// and annex E).
const Version kVersions[] = {{21, 19, 7, 0}, {25, 34, 10, 18}, {29, 55, 15, 22}};
constexpr int kMaxCodewords = 70;

// Product in GF(256) with the standard's polynomial 0x11D.
uint8_t multiply(uint8_t a, uint8_t b) {
    int product = 0;
    for (int i = 7; i >= 0; i--) {
        product = (product << 1) ^ ((product >> 7) * 0x11D);
        if ((b >> i) & 1) product ^= a;
    }
    return (uint8_t)product;
}

// Reed-Solomon: appends `checkBytes` to the `dataBytes` at the start of `words`.
void appendCheckBytes(uint8_t* words, int dataBytes, int checkBytes) {
    uint8_t divisor[16] = {};
    divisor[checkBytes - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < checkBytes; i++) {
        for (int j = 0; j < checkBytes; j++) {
            divisor[j] = multiply(divisor[j], root);
            if (j + 1 < checkBytes) divisor[j] ^= divisor[j + 1];
        }
        root = multiply(root, 2);
    }
    uint8_t* rest = words + dataBytes;
    memset(rest, 0, checkBytes);
    for (int i = 0; i < dataBytes; i++) {
        const uint8_t factor = words[i] ^ rest[0];
        memmove(rest, rest + 1, checkBytes - 1);
        rest[checkBytes - 1] = 0;
        for (int j = 0; j < checkBytes; j++) rest[j] ^= multiply(divisor[j], factor);
    }
}

struct Canvas {
    QrCode code;
    uint32_t fixed[kQrMaxSize] = {};  // modules that belong to a pattern

    void put(int x, int y, bool dark) {
        if (x < 0 || y < 0 || x >= code.size || y >= code.size) return;
        const uint32_t bit = 1u << x;
        code.rows[y] = dark ? (code.rows[y] | bit) : (code.rows[y] & ~bit);
        fixed[y] |= bit;
    }
};

int larger(int a, int b) { return a > b ? a : b; }

void drawPatterns(Canvas& c, int alignment) {
    const int size = c.code.size;
    for (int i = 0; i < size; i++) {
        c.put(6, i, i % 2 == 0);
        c.put(i, 6, i % 2 == 0);
    }
    const int corners[3][2] = {{3, 3}, {size - 4, 3}, {3, size - 4}};
    for (const auto& corner : corners) {
        for (int dy = -4; dy <= 4; dy++) {
            for (int dx = -4; dx <= 4; dx++) {
                const int ring = larger(abs(dx), abs(dy));
                c.put(corner[0] + dx, corner[1] + dy, ring != 2 && ring != 4);
            }
        }
    }
    if (alignment) {
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                c.put(alignment + dx, alignment + dy, larger(abs(dx), abs(dy)) != 1);
            }
        }
    }
}

// The error correction level and the mask, twice, with their own check bits.
void drawFormat(Canvas& c, int mask) {
    const int size = c.code.size;
    const int data = (1 << 3) | mask;  // 01: level L
    int rest = data;
    for (int i = 0; i < 10; i++) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
    const int bits = ((data << 10) | rest) ^ 0x5412;
    auto bit = [bits](int i) { return ((bits >> i) & 1) != 0; };

    for (int i = 0; i <= 5; i++) c.put(8, i, bit(i));
    c.put(8, 7, bit(6));
    c.put(8, 8, bit(7));
    c.put(7, 8, bit(8));
    for (int i = 9; i < 15; i++) c.put(14 - i, 8, bit(i));

    for (int i = 0; i < 8; i++) c.put(size - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; i++) c.put(8, size - 15 + i, bit(i));
    c.put(8, size - 8, true);
}

void drawData(Canvas& c, const uint8_t* words, int count) {
    const int size = c.code.size;
    int i = 0;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;  // the timing pattern's column
        for (int step = 0; step < size; step++) {
            const bool up = ((right + 1) & 2) == 0;
            const int y = up ? size - 1 - step : step;
            for (int x = right; x > right - 2; x--) {
                if ((c.fixed[y] >> x) & 1) continue;
                // Beyond the last codeword up to seven modules remain: light.
                if (i < count * 8 && ((words[i >> 3] >> (7 - (i & 7))) & 1)) c.code.rows[y] |= 1u << x;
                i++;
            }
        }
    }
}

bool masked(int mask, int x, int y) {
    switch (mask) {
        case 0: return (x + y) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (x + y) % 3 == 0;
        case 4: return (x / 3 + y / 2) % 2 == 0;
        case 5: return x * y % 2 + x * y % 3 == 0;
        case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
        default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

void applyMask(Canvas& c, int mask) {
    for (int y = 0; y < c.code.size; y++) {
        for (int x = 0; x < c.code.size; x++) {
            if (!((c.fixed[y] >> x) & 1) && masked(mask, x, y)) c.code.rows[y] ^= 1u << x;
        }
    }
}

// How hard the code is to read, by the standard's four rules.
int penalty(const QrCode& code) {
    const int size = code.size;
    int total = 0;
    int darkCount = 0;
    for (int axis = 0; axis < 2; axis++) {
        for (int a = 0; a < size; a++) {
            int run = 0;
            bool last = false;
            uint32_t window = 0;
            for (int b = 0; b < size; b++) {
                const bool dark = axis ? code.dark(a, b) : code.dark(b, a);
                run = (b > 0 && dark == last) ? run + 1 : 1;
                last = dark;
                if (run == 5) total += 3;
                else if (run > 5) total += 1;
                // Something that looks like the corner of a finder pattern.
                window = ((window << 1) | (dark ? 1 : 0)) & 0x7FF;
                if (b >= 10 && (window == 0x5D0 || window == 0x05D)) total += 40;
            }
        }
    }
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            const bool dark = code.dark(x, y);
            if (dark) darkCount++;
            if (x + 1 < size && y + 1 < size && dark == code.dark(x + 1, y) &&
                dark == code.dark(x, y + 1) && dark == code.dark(x + 1, y + 1)) total += 3;
        }
    }
    const int percent = darkCount * 100 / (size * size);
    return total + abs(percent - 50) / 5 * 10;
}

}  // namespace

bool makeQrCode(const char* text, QrCode* out) {
    if (!text || !out) return false;
    const size_t length = strlen(text);
    if (length == 0 || length > kQrMaxTextBytes) return false;

    const Version* version = nullptr;
    for (const Version& v : kVersions) {
        // 4 bits of mode, 8 of length, 4 to finish: two bytes on top.
        if ((int)length + 2 <= v.dataBytes) {
            version = &v;
            break;
        }
    }
    if (!version) return false;

    uint8_t words[kMaxCodewords] = {};
    words[0] = (uint8_t)(0x40 | (length >> 4));
    words[1] = (uint8_t)(length << 4);
    for (size_t i = 0; i < length; i++) {
        const uint8_t c = (uint8_t)text[i];
        words[i + 1] |= c >> 4;
        words[i + 2] = (uint8_t)(c << 4);
    }
    for (int i = (int)length + 2, pad = 0; i < version->dataBytes; i++, pad ^= 1) words[i] = pad ? 0x11 : 0xEC;
    appendCheckBytes(words, version->dataBytes, version->checkBytes);

    Canvas plain;
    plain.code.size = version->size;
    drawPatterns(plain, version->alignment);
    drawFormat(plain, 0);  // reserves the place
    drawData(plain, words, version->dataBytes + version->checkBytes);

    int best = -1;
    for (int mask = 0; mask < 8; mask++) {
        Canvas candidate = plain;
        applyMask(candidate, mask);
        drawFormat(candidate, mask);
        const int score = penalty(candidate.code);
        if (best < 0 || score < best) {
            best = score;
            *out = candidate.code;
        }
    }
    return true;
}

}  // namespace display
