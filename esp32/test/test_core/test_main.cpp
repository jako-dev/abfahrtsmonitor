// Host-side unit tests for the pure helpers in lib/core.
// Run with:  pio test -e native
#include <unity.h>

#include <string.h>

#include <initializer_list>

#include "core_board_note.h"
#include "core_buttons.h"
#include "core_dimming.h"
#include "core_http.h"
#include "core_image.h"
#include "core_manifest.h"
#include "core_power.h"
#include "core_text.h"
#include "core_time.h"
#include "core_version.h"

void setUp() {}
void tearDown() {}

static int64_t parsed(const char* text) {
    int64_t out = -1;
    TEST_ASSERT_TRUE_MESSAGE(core::parseIso8601(text, &out), text);
    return out;
}

static void test_epoch_reference_points() {
    TEST_ASSERT_EQUAL_INT64(0, parsed("1970-01-01T00:00:00Z"));
    TEST_ASSERT_EQUAL_INT64(951782400, parsed("2000-02-29T00:00:00Z"));   // leap day
    TEST_ASSERT_EQUAL_INT64(1798243200, parsed("2026-12-26T00:00:00Z"));
}

// The bug this replaced: a summer (+02:00) departure came out an hour late.
static void test_offset_is_applied_in_summer_and_winter() {
    TEST_ASSERT_EQUAL_INT64(parsed("2026-07-06T11:09:00Z"), parsed("2026-07-06T13:09:00+02:00"));
    TEST_ASSERT_EQUAL_INT64(parsed("2026-01-06T12:09:00Z"), parsed("2026-01-06T13:09:00+01:00"));
    TEST_ASSERT_EQUAL_INT64(parsed("2026-07-06T18:09:00Z"), parsed("2026-07-06T13:09:00-05:00"));
}

static void test_offset_crossing_midnight_and_year() {
    TEST_ASSERT_EQUAL_INT64(parsed("2026-12-31T23:30:00Z"), parsed("2027-01-01T00:30:00+01:00"));
    TEST_ASSERT_EQUAL_INT64(parsed("2026-03-01T00:30:00Z"), parsed("2026-02-28T23:30:00-01:00"));
}

static void test_accepted_variants() {
    const int64_t want = parsed("2026-05-06T11:09:00Z");
    TEST_ASSERT_EQUAL_INT64(want, parsed("2026-05-06T11:09:00"));          // no offset = UTC
    TEST_ASSERT_EQUAL_INT64(want, parsed("2026-05-06T11:09:00.123Z"));
    TEST_ASSERT_EQUAL_INT64(want, parsed("2026-05-06T13:09:00.5+0200"));
    TEST_ASSERT_EQUAL_INT64(want, parsed("2026-05-06T13:09:00+02"));
}

static void test_rejects_malformed() {
    int64_t out = 42;
    const char* bad[] = {
        "", "garbage", "2026-05-06", "2026-05-06T13:09", "2026-13-06T13:09:00Z",
        "2026-05-06T25:09:00Z", "2026-05-06T13:09:00+2", "2026-05-06T13:09:00Zjunk",
        "2026-05-06T13:09:00.+02:00", "26-05-06T13:09:00Z"
    };
    for (const char* text : bad) {
        TEST_ASSERT_FALSE_MESSAGE(core::parseIso8601(text, &out), text);
    }
    TEST_ASSERT_FALSE(core::parseIso8601(nullptr, &out));
    TEST_ASSERT_EQUAL_INT64(42, out);  // untouched on failure
}

static void test_minutes_until() {
    TEST_ASSERT_EQUAL_INT(0, core::minutesUntil(100, 100));
    TEST_ASSERT_EQUAL_INT(0, core::minutesUntil(100, 500));     // already gone
    TEST_ASSERT_EQUAL_INT(0, core::minutesUntil(159, 100));     // 59 s rounds down
    TEST_ASSERT_EQUAL_INT(1, core::minutesUntil(160, 100));
    TEST_ASSERT_EQUAL_INT(90, core::minutesUntil(5400, 0));
}

static void test_plausible_epoch() {
    TEST_ASSERT_FALSE(core::isPlausibleEpoch(0));
    TEST_ASSERT_FALSE(core::isPlausibleEpoch(3600 * 24 * 30));  // a month after boot at 1970
    TEST_ASSERT_TRUE(core::isPlausibleEpoch(1798243200));
}

static void test_version_ordering() {
    TEST_ASSERT_TRUE(core::compareVersions("1.2.3", "1.2.3") == 0);
    TEST_ASSERT_TRUE(core::compareVersions("v1.2.3", "1.2.3") == 0);
    TEST_ASSERT_TRUE(core::compareVersions("1.10.0", "1.9.9") > 0);   // numeric, not lexical
    TEST_ASSERT_TRUE(core::compareVersions("0.9.0", "1.0.0") < 0);
    TEST_ASSERT_TRUE(core::compareVersions("1.2", "1.2.0") == 0);
    TEST_ASSERT_TRUE(core::compareVersions("1.2.0-rc1", "1.2.0") < 0);
}

static void test_only_strictly_newer_is_an_update() {
    TEST_ASSERT_TRUE(core::isNewerVersion("v1.1.0", "1.0.0"));
    TEST_ASSERT_FALSE(core::isNewerVersion("v1.0.0", "1.0.0"));   // same
    TEST_ASSERT_FALSE(core::isNewerVersion("v0.1.0", "1.0.0"));   // a downgrade is not an update
    TEST_ASSERT_FALSE(core::isNewerVersion("latest", "1.0.0"));   // not a version
    TEST_ASSERT_FALSE(core::isNewerVersion("", "1.0.0"));
    TEST_ASSERT_FALSE(core::isNewerVersion("1.2.0", "dev"));
    TEST_ASSERT_FALSE(core::isNewerVersion("1.2.3.4", "1.0.0"));
    TEST_ASSERT_FALSE(core::isNewerVersion("1..2", "1.0.0"));
}

static void test_host_allowlist() {
    const char* allowed[] = {"192.168.1.50", "abfahrtsmonitor.local", "", nullptr, "192.168.4.1"};
    const int n = 5;
    TEST_ASSERT_TRUE(core::isAllowedHost("192.168.1.50", allowed, n));
    TEST_ASSERT_TRUE(core::isAllowedHost("192.168.1.50:80", allowed, n));
    TEST_ASSERT_TRUE(core::isAllowedHost("Abfahrtsmonitor.LOCAL", allowed, n));
    TEST_ASSERT_TRUE(core::isAllowedHost("abfahrtsmonitor.local.", allowed, n));
    TEST_ASSERT_TRUE(core::isAllowedHost("192.168.4.1", allowed, n));
    // DNS rebinding: the attacker's own name, pointed at the device.
    TEST_ASSERT_FALSE(core::isAllowedHost("evil.example", allowed, n));
    TEST_ASSERT_FALSE(core::isAllowedHost("abfahrtsmonitor.local.evil.example", allowed, n));
    TEST_ASSERT_FALSE(core::isAllowedHost("192.168.1.5", allowed, n));
    TEST_ASSERT_FALSE(core::isAllowedHost("", allowed, n));
    TEST_ASSERT_FALSE(core::isAllowedHost(nullptr, allowed, n));
    TEST_ASSERT_FALSE(core::isAllowedHost("192.168.1.50:99999", allowed, n));
    TEST_ASSERT_FALSE(core::isAllowedHost("user@192.168.1.50", allowed, n));
}

static void test_same_origin() {
    TEST_ASSERT_TRUE(core::isSameOrigin("http://abfahrtsmonitor.local", "abfahrtsmonitor.local"));
    TEST_ASSERT_TRUE(core::isSameOrigin("http://192.168.1.50/", "192.168.1.50:80"));
    TEST_ASSERT_TRUE(core::isSameOrigin("HTTP://Abfahrtsmonitor.local/page?x=1", "abfahrtsmonitor.local"));
    // Cross-site form post.
    TEST_ASSERT_FALSE(core::isSameOrigin("https://evil.example", "abfahrtsmonitor.local"));
    TEST_ASSERT_FALSE(core::isSameOrigin("http://evil.example", "abfahrtsmonitor.local"));
    TEST_ASSERT_FALSE(core::isSameOrigin("http://abfahrtsmonitor.local.evil.example", "abfahrtsmonitor.local"));
    TEST_ASSERT_FALSE(core::isSameOrigin("http://evil.example/http://abfahrtsmonitor.local", "abfahrtsmonitor.local"));
    TEST_ASSERT_FALSE(core::isSameOrigin("http://abfahrtsmonitor.local@evil.example", "abfahrtsmonitor.local"));
    TEST_ASSERT_FALSE(core::isSameOrigin("http://abfahrtsmonitor.local:8080", "abfahrtsmonitor.local"));
    TEST_ASSERT_FALSE(core::isSameOrigin("null", "abfahrtsmonitor.local"));     // sandboxed iframe
    TEST_ASSERT_FALSE(core::isSameOrigin("", "abfahrtsmonitor.local"));
    TEST_ASSERT_FALSE(core::isSameOrigin(nullptr, "abfahrtsmonitor.local"));
}

static void test_trusted_origin_decision() {
    const char* host = "192.168.1.50";
    TEST_ASSERT_TRUE(core::isTrustedOrigin("http://192.168.1.50", nullptr, host));
    TEST_ASSERT_FALSE(core::isTrustedOrigin("http://evil.example", "http://192.168.1.50/", host));  // Origin wins
    TEST_ASSERT_TRUE(core::isTrustedOrigin(nullptr, "http://192.168.1.50/", host));
    TEST_ASSERT_FALSE(core::isTrustedOrigin("", "http://evil.example/", host));
    TEST_ASSERT_FALSE(core::isTrustedOrigin("null", nullptr, host));
    TEST_ASSERT_TRUE(core::isTrustedOrigin(nullptr, nullptr, host));    // curl, scripts
}

void test_release_tag_is_url_safe() {
    TEST_ASSERT_TRUE(core::isSafeReleaseTag("v1.2.3"));
    TEST_ASSERT_TRUE(core::isSafeReleaseTag("1.0.0-rc_1"));
    TEST_ASSERT_FALSE(core::isSafeReleaseTag(""));
    TEST_ASSERT_FALSE(core::isSafeReleaseTag(nullptr));
    TEST_ASSERT_FALSE(core::isSafeReleaseTag("v1/../../x"));
    TEST_ASSERT_FALSE(core::isSafeReleaseTag("v1..2"));
    TEST_ASSERT_FALSE(core::isSafeReleaseTag("v1 2"));
    TEST_ASSERT_FALSE(core::isSafeReleaseTag("v1?x=1"));
    TEST_ASSERT_FALSE(core::isSafeReleaseTag("a123456789012345678901234567890123"));
}

void test_digest_matches_hex() {
    const uint8_t digest[4] = {0x00, 0xAB, 0x10, 0xFF};
    TEST_ASSERT_TRUE(core::digestEqualsHex(digest, 4, "00ab10ff"));
    TEST_ASSERT_TRUE(core::digestEqualsHex(digest, 4, "00AB10FF"));
    TEST_ASSERT_FALSE(core::digestEqualsHex(digest, 4, "00ab10fe"));
    TEST_ASSERT_FALSE(core::digestEqualsHex(digest, 4, "00ab10"));
    TEST_ASSERT_FALSE(core::digestEqualsHex(digest, 4, "00ab10ff00"));
    TEST_ASSERT_FALSE(core::digestEqualsHex(digest, 4, "00ab10fg"));
    TEST_ASSERT_FALSE(core::digestEqualsHex(digest, 4, nullptr));
    TEST_ASSERT_TRUE(core::isHexDigest("0123456789abcdefABCDEF00", 12));
    TEST_ASSERT_FALSE(core::isHexDigest("0123", 3));
}

// ===== Which board an image is for =====

// The first bytes of an application image as esptool writes it, with this
// firmware's board marker behind the application description. `board` may be
// nullptr for an image that carries no marker.
static void makeImageHead(uint8_t* head, uint16_t chipId, const char* board) {
    memset(head, 0x5A, core::kImageHeadSize);
    head[0] = 0xE9;
    head[12] = (uint8_t)(chipId & 0xFF);
    head[13] = (uint8_t)(chipId >> 8);
    const uint8_t appDescMagic[4] = {0x32, 0x54, 0xCD, 0xAB};
    memcpy(head + 0x20, appDescMagic, sizeof(appDescMagic));
    if (board) {
        core::BoardMarker marker = {CORE_BOARD_MARKER_MAGIC, {0}};
        strncpy(marker.board, board, sizeof(marker.board) - 1);
        memcpy(head + core::kImageBoardMarkerOffset, &marker, sizeof(marker));
    }
}

static const uint16_t CHIP_ESP32 = 0x0000;
static const uint16_t CHIP_ESP32S3 = 0x0009;

static void test_board_id_is_file_name_safe() {
    TEST_ASSERT_TRUE(core::isValidBoardId("esp32dev"));
    TEST_ASSERT_TRUE(core::isValidBoardId("matrixportal-s3"));
    TEST_ASSERT_TRUE(core::isValidBoardId("a"));
    TEST_ASSERT_TRUE(core::isValidBoardId("12345678901234567890123"));    // 23, the longest that fits
    TEST_ASSERT_FALSE(core::isValidBoardId("123456789012345678901234"));  // 24: no room for the NUL
    TEST_ASSERT_FALSE(core::isValidBoardId(""));
    TEST_ASSERT_FALSE(core::isValidBoardId(nullptr));
    TEST_ASSERT_FALSE(core::isValidBoardId("-s3"));
    TEST_ASSERT_FALSE(core::isValidBoardId("ESP32dev"));
    TEST_ASSERT_FALSE(core::isValidBoardId("esp32 dev"));
    TEST_ASSERT_FALSE(core::isValidBoardId("esp32/dev"));
    TEST_ASSERT_FALSE(core::isValidBoardId("../esp32dev"));
    TEST_ASSERT_FALSE(core::isValidBoardId("esp32dev.bin"));
    TEST_ASSERT_FALSE(core::isValidBoardId("esp32_dev"));
}

static void test_image_for_this_board_is_accepted() {
    uint8_t head[core::kImageHeadSize];
    makeImageHead(head, CHIP_ESP32, "esp32dev");
    TEST_ASSERT_EQUAL(core::IMAGE_OK, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));
    makeImageHead(head, CHIP_ESP32S3, "matrixportal-s3");
    TEST_ASSERT_EQUAL(core::IMAGE_OK, core::checkImageHead(head, sizeof(head), CHIP_ESP32S3, "matrixportal-s3"));
    // More of the image than needed does no harm.
    uint8_t longer[core::kImageHeadSize + 100];
    memset(longer, 0, sizeof(longer));
    memcpy(longer, head, sizeof(head));
    TEST_ASSERT_EQUAL(core::IMAGE_OK, core::checkImageHead(longer, sizeof(longer), CHIP_ESP32S3, "matrixportal-s3"));
}

// The case this exists for: the image of one board offered to the other.
static void test_image_for_another_board_is_refused() {
    uint8_t head[core::kImageHeadSize];
    makeImageHead(head, CHIP_ESP32S3, "matrixportal-s3");
    TEST_ASSERT_EQUAL(core::IMAGE_WRONG_BOARD, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));
    makeImageHead(head, CHIP_ESP32, "esp32dev");
    TEST_ASSERT_EQUAL(core::IMAGE_WRONG_BOARD, core::checkImageHead(head, sizeof(head), CHIP_ESP32S3, "matrixportal-s3"));

    // Same chip, other board: the chip ID alone would have let it through.
    makeImageHead(head, CHIP_ESP32S3, "other-s3-board");
    TEST_ASSERT_EQUAL(core::IMAGE_WRONG_BOARD, core::checkImageHead(head, sizeof(head), CHIP_ESP32S3, "matrixportal-s3"));
    // Same name, other chip: a marker that lies does not get past the header.
    makeImageHead(head, CHIP_ESP32, "matrixportal-s3");
    TEST_ASSERT_EQUAL(core::IMAGE_WRONG_BOARD, core::checkImageHead(head, sizeof(head), CHIP_ESP32S3, "matrixportal-s3"));
    // The ID is compared whole, not by its beginning.
    makeImageHead(head, CHIP_ESP32, "esp32dev-v2");
    TEST_ASSERT_EQUAL(core::IMAGE_WRONG_BOARD, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));
    makeImageHead(head, CHIP_ESP32, "esp32dev");
    TEST_ASSERT_EQUAL(core::IMAGE_WRONG_BOARD, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev-v2"));
    // A device that cannot name its own board takes nothing.
    TEST_ASSERT_EQUAL(core::IMAGE_WRONG_BOARD, core::checkImageHead(head, sizeof(head), CHIP_ESP32, ""));
    TEST_ASSERT_EQUAL(core::IMAGE_WRONG_BOARD, core::checkImageHead(head, sizeof(head), CHIP_ESP32, nullptr));
}

static void test_image_without_marker_is_not_firmware() {
    uint8_t head[core::kImageHeadSize];

    // Built before boards were told apart, or another project's firmware.
    makeImageHead(head, CHIP_ESP32, nullptr);
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));

    // Too short to tell, down to nothing at all.
    makeImageHead(head, CHIP_ESP32, "esp32dev");
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, sizeof(head) - 1, CHIP_ESP32, "esp32dev"));
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, 0, CHIP_ESP32, "esp32dev"));
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(nullptr, sizeof(head), CHIP_ESP32, "esp32dev"));

    // Not an image: a text file, a merged flash dump that starts elsewhere.
    makeImageHead(head, CHIP_ESP32, "esp32dev");
    head[0] = '{';
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));

    // A bootloader image has the magic byte but no application description.
    makeImageHead(head, CHIP_ESP32, "esp32dev");
    head[0x20] ^= 0xFF;
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));

    // A marker whose board field is not a clean, terminated ID.
    makeImageHead(head, CHIP_ESP32, "esp32dev");
    memset(head + core::kImageBoardMarkerOffset + 8, 'a', 24);  // no NUL
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));
    makeImageHead(head, CHIP_ESP32, "esp32dev");
    head[core::kImageBoardMarkerOffset + 8 + 20] = 'x';  // something behind the NUL
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));
    makeImageHead(head, CHIP_ESP32, "ESP32DEV");
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "ESP32DEV"));
    makeImageHead(head, CHIP_ESP32, "");
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE, core::checkImageHead(head, sizeof(head), CHIP_ESP32, "esp32dev"));
}

static void test_image_names_its_board() {
    uint8_t head[core::kImageHeadSize];
    char board[24];
    makeImageHead(head, CHIP_ESP32S3, "matrixportal-s3");
    TEST_ASSERT_TRUE(core::imageBoardId(head, sizeof(head), board, sizeof(board)));
    TEST_ASSERT_EQUAL_STRING("matrixportal-s3", board);

    makeImageHead(head, CHIP_ESP32, nullptr);
    strcpy(board, "stale");
    TEST_ASSERT_FALSE(core::imageBoardId(head, sizeof(head), board, sizeof(board)));
    TEST_ASSERT_EQUAL_STRING("", board);

    // A buffer the ID does not fit into is left empty, not overrun.
    makeImageHead(head, CHIP_ESP32S3, "matrixportal-s3");
    char tiny[8] = "1234567";
    TEST_ASSERT_FALSE(core::imageBoardId(head, sizeof(head), tiny, sizeof(tiny)));
    TEST_ASSERT_EQUAL_STRING("", tiny);
}

// An upload arrives in pieces of whatever size the network delivers.
static void test_image_head_is_collected_from_pieces() {
    uint8_t image[core::kImageHeadSize + 50];
    makeImageHead(image, CHIP_ESP32S3, "matrixportal-s3");
    memset(image + core::kImageHeadSize, 0xEE, 50);

    // One byte at a time.
    core::ImageHead head;
    for (size_t i = 0; i < core::kImageHeadSize; i++) {
        TEST_ASSERT_FALSE(head.complete());
        TEST_ASSERT_EQUAL_UINT(1, head.feed(image + i, 1));
    }
    TEST_ASSERT_TRUE(head.complete());
    TEST_ASSERT_EQUAL_UINT(0, head.feed(image, 10));  // takes no more
    TEST_ASSERT_EQUAL_MEMORY(image, head.bytes, core::kImageHeadSize);
    TEST_ASSERT_EQUAL(core::IMAGE_OK, core::checkImageHead(head.bytes, head.length, CHIP_ESP32S3, "matrixportal-s3"));

    // Two uneven pieces, the second reaching past the head: only the missing
    // part is taken, the rest is the caller's to write.
    head.reset();
    TEST_ASSERT_EQUAL_UINT(100, head.feed(image, 100));
    TEST_ASSERT_EQUAL_UINT(core::kImageHeadSize - 100, head.feed(image + 100, sizeof(image) - 100));
    TEST_ASSERT_TRUE(head.complete());
    TEST_ASSERT_EQUAL_MEMORY(image, head.bytes, core::kImageHeadSize);

    // Everything at once.
    head.reset();
    TEST_ASSERT_EQUAL_UINT(core::kImageHeadSize, head.feed(image, sizeof(image)));
    TEST_ASSERT_TRUE(head.complete());

    // A file that ends before the head is full never becomes complete, and
    // what there is of it is not an image.
    head.reset();
    head.feed(image, 40);
    TEST_ASSERT_FALSE(head.complete());
    TEST_ASSERT_EQUAL(core::IMAGE_NOT_FIRMWARE,
                      core::checkImageHead(head.bytes, head.length, CHIP_ESP32S3, "matrixportal-s3"));
    TEST_ASSERT_EQUAL_UINT(0, head.feed(nullptr, 10));
}

// ===== Brightness for a panel driver that has no brightness control =====

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// The driver's step (0..31) a table entry is nearest to.
static int dimStep(uint16_t fine) {
    return (fine + core::kDimmingStep / 2) / core::kDimmingStep;
}

static void test_dimming_table_follows_the_eye() {
    core::Dimming table;

    // Full brightness: black stays black, white stays white, and a mid grey
    // (half the number) is about a fifth of the light, not half.
    core::dimmingTable(255, table);
    TEST_ASSERT_EQUAL_UINT16(0, table.steps[0]);
    TEST_ASSERT_EQUAL_UINT16(31 * core::kDimmingStep, table.steps[31]);
    TEST_ASSERT_EQUAL_INT(6, dimStep(table.steps[16]));

    // The firmware's default brightness (80 of 255): a third of the light.
    core::dimmingTable(80, table);
    TEST_ASSERT_EQUAL_INT(10, dimStep(table.steps[31]));
    TEST_ASSERT_EQUAL_INT(2, dimStep(table.steps[16]));

    // Off is off.
    core::dimmingTable(0, table);
    for (size_t i = 0; i < core::kDimmingLevels; i++) TEST_ASSERT_EQUAL_UINT16(0, table.steps[i]);
}

// Whatever the brightness: brighter never becomes darker, and a level that
// is lit never counts as off.
static void test_dimming_never_reorders_or_loses_a_level() {
    core::Dimming table;
    for (int brightness = 1; brightness <= 255; brightness++) {
        core::dimmingTable((uint8_t)brightness, table);
        TEST_ASSERT_EQUAL_UINT16(0, table.steps[0]);
        for (size_t i = 1; i < core::kDimmingLevels; i++) {
            TEST_ASSERT_TRUE(table.steps[i] >= 1);
            TEST_ASSERT_TRUE(table.steps[i] <= 31 * core::kDimmingStep);
            TEST_ASSERT_TRUE(table.steps[i] >= table.steps[i - 1]);
        }
    }
    // More brightness never makes a level darker either.
    core::Dimming dimmer;
    core::dimmingTable(1, dimmer);
    for (int brightness = 2; brightness <= 255; brightness++) {
        core::dimmingTable((uint8_t)brightness, table);
        for (size_t i = 0; i < core::kDimmingLevels; i++) TEST_ASSERT_TRUE(table.steps[i] >= dimmer.steps[i]);
        dimmer = table;
    }
}

// The lowest brightness still leaves a step between black and white: a text
// has to stay apart from a background that is lit.
static void test_dimming_keeps_two_steps_at_the_lowest_brightness() {
    core::Dimming lowest;
    core::dimmingTable(core::kDimmingMinBrightness, lowest);
    TEST_ASSERT_EQUAL_INT(2, dimStep(lowest.steps[31]));

    // Anything lower, other than off, is that brightness.
    core::Dimming table;
    for (int brightness = 1; brightness < core::kDimmingMinBrightness; brightness++) {
        core::dimmingTable((uint8_t)brightness, table);
        TEST_ASSERT_EQUAL_MEMORY(lowest.steps, table.steps, sizeof(lowest.steps));
    }
    // The setting just below it would have been a single step, which is why
    // the limit is where it is.
    TEST_ASSERT_TRUE(31.0f * (core::kDimmingMinBrightness - 1) / 255.0f < 1.5f);

    for (int brightness = 1; brightness <= 255; brightness++) {
        core::dimmingTable((uint8_t)brightness, table);
        const uint16_t white = core::dimColor(0xFFFF, table);
        TEST_ASSERT_TRUE((white & 0x1F) >= 2);
    }
}

// The three channels of what dimColor() returns, as the driver's steps.
struct DimSteps {
    int r, g, b;
};
static DimSteps dimSteps(uint16_t rgb565Colour, const core::Dimming& table) {
    const uint16_t out = core::dimColor(rgb565Colour, table);
    // Green's sixth bit only repeats its top one.
    const int g6 = (out >> 5) & 0x3F;
    TEST_ASSERT_EQUAL_INT(((g6 >> 1) << 1) | (g6 >> 5), g6);
    return {(out >> 11) & 0x1F, g6 >> 1, out & 0x1F};
}

static void test_dimmed_colours_keep_their_hue() {
    core::Dimming table;

    core::dimmingTable(255, table);
    TEST_ASSERT_EQUAL_HEX16(0x0000, core::dimColor(0x0000, table));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, core::dimColor(0xFFFF, table));
    TEST_ASSERT_EQUAL_HEX16(0xF800, core::dimColor(0xF800, table));  // pure red stays pure red
    TEST_ASSERT_EQUAL_HEX16(0x07E0, core::dimColor(0x07E0, table));
    TEST_ASSERT_EQUAL_HEX16(0x001F, core::dimColor(0x001F, table));

    // A grey has the same step on all three channels at every brightness.
    for (int brightness = 1; brightness <= 255; brightness++) {
        core::dimmingTable((uint8_t)brightness, table);
        for (int value = 0; value <= 255; value += 5) {
            const DimSteps grey = dimSteps(rgb565((uint8_t)value, (uint8_t)value, (uint8_t)value), table);
            TEST_ASSERT_EQUAL_INT(grey.r, grey.g);
            TEST_ASSERT_EQUAL_INT(grey.r, grey.b);
        }
    }

    core::dimmingTable(40, table);
    // The one bit green has more than red and blue takes no part: a colour
    // that is nothing but that bit is black.
    TEST_ASSERT_EQUAL_HEX16(0x0000, core::dimColor(0x0020, table));
    // A channel that is off stays off: amber does not turn white.
    const DimSteps amber = dimSteps(rgb565(255, 163, 0), table);
    TEST_ASSERT_EQUAL_INT(0, amber.b);
    TEST_ASSERT_TRUE(amber.r > amber.g);  // still more red than green
    TEST_ASSERT_TRUE(amber.g > 0);
}

// Whatever was drawn stays on the panel, and nothing lights up that was not
// drawn: every colour there is, at four brightnesses.
static void test_dimming_drops_no_colour_and_adds_no_channel() {
    core::Dimming table;
    for (int brightness : {1, (int)core::kDimmingMinBrightness, 80, 255}) {
        core::dimmingTable((uint8_t)brightness, table);
        for (int r = 0; r < 32; r++) {
            for (int g = 0; g < 32; g++) {
                for (int b = 0; b < 32; b++) {
                    const uint16_t colour = (uint16_t)((r << 11) | (g << 6) | b);
                    const uint16_t out = core::dimColor(colour, table);
                    const int outR = (out >> 11) & 0x1F, outG = (out >> 6) & 0x1F, outB = out & 0x1F;
                    if (colour == 0) {
                        TEST_ASSERT_EQUAL_HEX16(0, out);
                    } else if (out == 0) {
                        TEST_FAIL_MESSAGE("a colour that was drawn came out black");
                    }
                    if ((r == 0 && outR != 0) || (g == 0 && outG != 0) || (b == 0 && outB != 0)) {
                        TEST_FAIL_MESSAGE("a channel that was off came out lit");
                    }
                    // The strongest channel going in is among the strongest coming out.
                    const int top = r > g ? (r > b ? r : b) : (g > b ? g : b);
                    const int outTop = outR > outG ? (outR > outB ? outR : outB) : (outG > outB ? outG : outB);
                    if ((r == top && outR != outTop) || (g == top && outG != outTop) || (b == top && outB != outTop)) {
                        TEST_FAIL_MESSAGE("the strongest channel of a colour did not stay the strongest");
                    }
                }
            }
        }
    }
}

// Turning the brightness up never makes a channel of a colour darker, and so
// never changes a colour back and forth: every colour, every brightness.
static void test_dimming_never_darkens_a_colour_when_brightness_rises() {
    static core::Dimming tables[256];
    for (int brightness = 0; brightness <= 255; brightness++) {
        core::dimmingTable((uint8_t)brightness, tables[brightness]);
    }
    for (int r = 0; r < 32; r++) {
        for (int g = 0; g < 32; g++) {
            for (int b = 0; b < 32; b++) {
                const uint16_t colour = (uint16_t)((r << 11) | (g << 6) | b);
                uint16_t before = 0;
                for (int brightness = 0; brightness <= 255; brightness++) {
                    const uint16_t now = core::dimColor(colour, tables[brightness]);
                    const bool darker = ((now >> 11) & 0x1F) < ((before >> 11) & 0x1F) ||
                                        ((now >> 6) & 0x1F) < ((before >> 6) & 0x1F) ||
                                        (now & 0x1F) < (before & 0x1F);
                    if (darker) TEST_FAIL_MESSAGE("a channel got darker when the brightness went up");
                    before = now;
                }
            }
        }
    }
}

// A colour darker than one step is shown in its own hue: its strongest
// channel, every channel with at least half its light, and no other. (At the
// lowest brightness, where the most colours are that dark.)
static void test_dimming_shows_a_dark_colour_in_its_own_hue() {
    core::Dimming table;
    core::dimmingTable(core::kDimmingMinBrightness, table);
    int dark = 0;
    for (int strong = 1; strong < 32; strong++) {
        if (table.steps[strong] >= core::kDimmingStep) continue;  // one step or more: not this rule
        for (int weak = 0; weak <= strong; weak++) {
            // Blue the strongest, red and green equally weaker.
            const DimSteps steps = dimSteps((uint16_t)((weak << 11) | (weak << 6) | strong), table);
            const int lit = 2u * table.light[weak] >= table.light[strong] ? 1 : 0;
            TEST_ASSERT_EQUAL_INT(1, steps.b);
            TEST_ASSERT_EQUAL_INT(lit, steps.r);
            TEST_ASSERT_EQUAL_INT(lit, steps.g);
            dark++;
        }
    }
    TEST_ASSERT_TRUE(dark > 100);  // the rule was really asked

    // The light row of kvb is a grey with a little more blue, not a blue...
    const DimSteps light = dimSteps(rgb565(0x8A, 0x92, 0xAA), table);
    TEST_ASSERT_EQUAL_INT(1, light.r);
    TEST_ASSERT_EQUAL_INT(1, light.g);
    TEST_ASSERT_EQUAL_INT(1, light.b);
    // ...and the stripes between them are a blue, not a grey.
    const DimSteps stripe = dimSteps(rgb565(0x0C, 0x1A, 0x50), table);
    TEST_ASSERT_EQUAL_INT(0, stripe.r);
    TEST_ASSERT_EQUAL_INT(0, stripe.g);
    TEST_ASSERT_EQUAL_INT(1, stripe.b);
}

// The designs with a lit background (mvg, db, sbahn_berlin, kvb) draw white
// on a dark blue. Its small parts of red and green must not be raised to the
// level of the blue, or the blue turns grey and, on a dim panel, the same as
// the text on it.
static void test_dimming_keeps_a_dark_blue_blue_and_apart_from_white() {
    const uint16_t grounds[] = {rgb565(0x00, 0x00, 0x70), rgb565(0x00, 0x14, 0x48), rgb565(0x0A, 0x0C, 0x6E),
                                rgb565(0x0C, 0x1A, 0x50)};
    core::Dimming table;
    for (int brightness = 1; brightness <= 255; brightness++) {
        core::dimmingTable((uint8_t)brightness, table);
        const DimSteps white = dimSteps(0xFFFF, table);
        for (uint16_t ground : grounds) {
            const DimSteps steps = dimSteps(ground, table);
            TEST_ASSERT_TRUE(steps.b >= 1);
            TEST_ASSERT_EQUAL_INT(0, steps.r);
            TEST_ASSERT_EQUAL_INT(0, steps.g);
            TEST_ASSERT_TRUE(white.b > steps.b);
        }
    }
}

// What core::foldToAscii makes of a UTF-8 string, decoded the way
// lib/display does it. The German umlauts and the sharp s never get here from
// the panel: lib/display picks them out first, and what it draws for them is
// checked in test_display. The function promises them all the same.
static void assertFolds(const char* expected, const char* utf8) {
    char out[64];
    size_t n = 0;
    const unsigned char* p = (const unsigned char*)utf8;
    while (*p && n < sizeof(out) - 1) {
        uint32_t cp = *p++;
        if ((cp & 0xE0) == 0xC0) {
            cp = ((cp & 0x1F) << 6) | (*p++ & 0x3F);
        } else if ((cp & 0xF0) == 0xE0) {
            cp = ((cp & 0x0F) << 12) | ((uint32_t)(p[0] & 0x3F) << 6) | (p[1] & 0x3F);
            p += 2;
        }
        out[n++] = core::foldToAscii(cp);
    }
    out[n] = '\0';
    TEST_ASSERT_EQUAL_STRING(expected, out);
}

static void test_station_names_fold_to_ascii() {
    // The German letters, as the function's header promises them.
    assertFolds("Schonhauser Allee", "Schönhauser Allee");
    assertFolds("AOUaous", "ÄÖÜäöüß");
    assertFolds("Cafe E", "Café È");

    // Names from the rest of Europe, as Transitous sends them.
    assertFolds("Kobenhavn H", "København H");
    assertFolds("Decin hlavni nadrazi", "Děčín hlavní nádraží");
    assertFolds("Chateau de Vincennes", "Château de Vincennes");
    assertFolds("Lodz Fabryczna", "Łódź Fabryczna");
    assertFolds("Malmo C", "Malmö C");
    assertFolds("Gyor", "Győr");
    assertFolds("A Coruna", "A Coruña");
    assertFolds("Besiktas", "Beşiktaş");
    assertFolds("Iasi", "Iași");
    assertFolds("Arhus", "Århus");
    assertFolds("Aeroport d'Orly", "Aéroport d’Orly");
    assertFolds("Arcueil - Laplace RER", "Arcueil – Laplace RER");

    // ASCII is untouched; what has no stand-in is marked, not dropped.
    TEST_ASSERT_EQUAL_CHAR('A', core::foldToAscii('A'));
    TEST_ASSERT_EQUAL_CHAR('~', core::foldToAscii('~'));
    TEST_ASSERT_EQUAL_CHAR('?', core::foldToAscii(0x0416));   // Cyrillic
    TEST_ASSERT_EQUAL_CHAR('?', core::foldToAscii(0x4E2D));   // CJK
    TEST_ASSERT_EQUAL_CHAR('?', core::foldToAscii(0x1F68B));  // emoji
    TEST_ASSERT_EQUAL_CHAR('?', core::foldToAscii(0x0080));

    // The table covers its whole range with letters (and the two signs in it).
    for (uint32_t cp = 0x00C0; cp <= 0x017F; cp++) {
        const char c = core::foldToAscii(cp);
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        TEST_ASSERT_TRUE_MESSAGE(letter || cp == 0x00D7 || cp == 0x00F7, "U+00C0..U+017F");
    }
    TEST_ASSERT_EQUAL_CHAR('A', core::foldToAscii(0x00C0));
    TEST_ASSERT_EQUAL_CHAR('s', core::foldToAscii(0x017F));
    TEST_ASSERT_EQUAL_CHAR('O', core::foldToAscii(0x00D8));
    TEST_ASSERT_EQUAL_CHAR('l', core::foldToAscii(0x0142));
    TEST_ASSERT_EQUAL_CHAR('z', core::foldToAscii(0x017E));
}

// ===== Night plan and on/off =====

static void test_night_runs_over_midnight() {
    core::NightPlan plan;  // 22 to 6, every day
    TEST_ASSERT_FALSE(plan.isNight(1, 21));
    TEST_ASSERT_TRUE(plan.isNight(1, 22));
    TEST_ASSERT_TRUE(plan.isNight(2, 0));
    TEST_ASSERT_TRUE(plan.isNight(2, 5));
    TEST_ASSERT_FALSE(plan.isNight(2, 6));
    TEST_ASSERT_TRUE(plan.isNight(0, 5));  // Sunday morning is Saturday's night
    TEST_ASSERT_TRUE(plan.isUniform());
    TEST_ASSERT_FALSE(plan.isNight(7, 23));
    TEST_ASSERT_FALSE(plan.isNight(1, 24));
}

static void test_each_day_has_its_own_night() {
    core::NightPlan plan;
    // Sunday to Thursday 22-6, Friday none, Saturday from midnight-ish: 1-9
    TEST_ASSERT_TRUE(core::parseNightPlan("22-6,22-6,22-6,22-6,22-6,-,1-9", &plan));
    TEST_ASSERT_FALSE(plan.isUniform());
    TEST_ASSERT_TRUE(plan.isNight(5, 3));    // Friday morning: Thursday's night
    TEST_ASSERT_FALSE(plan.isNight(5, 23));  // Friday evening: none
    TEST_ASSERT_FALSE(plan.isNight(6, 0));
    TEST_ASSERT_TRUE(plan.isNight(6, 1));
    TEST_ASSERT_TRUE(plan.isNight(6, 8));
    TEST_ASSERT_FALSE(plan.isNight(6, 9));
    TEST_ASSERT_FALSE(plan.isNight(0, 3));   // Saturday's was over at 9
    // Equal hours are no night, as before there were nights per day.
    TEST_ASSERT_TRUE(core::parseNightPlan("6-6,6-6,6-6,6-6,6-6,6-6,6-6", &plan));
    for (int h = 0; h < 24; h++) TEST_ASSERT_FALSE(plan.isNight(3, h));
}

static void test_night_plan_text() {
    core::NightPlan plan;
    char text[core::kNightPlanTextBytes];
    core::formatNightPlan(plan, text);
    TEST_ASSERT_EQUAL_STRING("22-6,22-6,22-6,22-6,22-6,22-6,22-6", text);
    for (core::Night& n : plan.days) { n.start = 23; n.end = 10; }
    core::formatNightPlan(plan, text);  // the longest there is
    TEST_ASSERT_EQUAL_UINT(core::kNightPlanTextBytes - 1, strlen(text));
    core::NightPlan again;
    TEST_ASSERT_TRUE(core::parseNightPlan(text, &again));
    TEST_ASSERT_EQUAL_UINT8(10, again.days[6].end);

    const char* const bad[] = {"", "22-6", "22-6,22-6,22-6,22-6,22-6,22-6", "24-6,-,-,-,-,-,-",
                               "-,-,-,-,-,-,-,", "-,-,-,-,-,-,-,-", "2-,-,-,-,-,-,-", "222-6,-,-,-,-,-,-",
                               "a-6,-,-,-,-,-,-", " -,-,-,-,-,-,-"};
    for (const char* t : bad) TEST_ASSERT_FALSE_MESSAGE(core::parseNightPlan(t, &again), t);
    TEST_ASSERT_EQUAL_UINT8(10, again.days[6].end);
    TEST_ASSERT_FALSE(core::parseNightPlan(nullptr, &again));
}

static void test_switch_and_night_together() {
    using core::Light;
    core::PowerSwitch power;
    TEST_ASSERT_TRUE(power.light() == Light::Normal);
    power.update(true, false);
    TEST_ASSERT_TRUE(power.light() == Light::NightOff);
    TEST_ASSERT_TRUE(power.isDark());

    // Switched on at night: lit until that night is over, dark the next.
    power.toggle();
    TEST_ASSERT_TRUE(power.light() == Light::Normal);
    power.update(true, false);
    TEST_ASSERT_TRUE(power.light() == Light::Normal);
    power.update(false, false);
    power.update(true, false);
    TEST_ASSERT_TRUE(power.light() == Light::NightOff);

    // Switched off: stays off through the morning.
    power.set(false);
    power.update(false, false);
    TEST_ASSERT_TRUE(power.light() == Light::Off);
    power.toggle();
    TEST_ASSERT_TRUE(power.light() == Light::Normal);

    // A dim night is lit: the button darkens it, and then lights it fully.
    power.update(true, true);
    TEST_ASSERT_TRUE(power.light() == Light::Dimmed);
    TEST_ASSERT_FALSE(power.isDark());
    power.toggle();
    TEST_ASSERT_TRUE(power.light() == Light::Off);
    power.toggle();
    TEST_ASSERT_TRUE(power.light() == Light::Normal);
}

// ===== Buttons =====

// Polls every 10 ms from `from` until `to`; returns the last event seen.
static core::Buttons::Event hold(core::Buttons& b, bool up, bool down, uint32_t from, uint32_t to) {
    core::Buttons::Event last = core::Buttons::None;
    for (uint32_t t = from; t != to; t += 10) {
        const core::Buttons::Event e = b.poll(up, down, t);
        if (e != core::Buttons::None) last = e;
    }
    return last;
}

static void test_button_taps() {
    using core::Buttons;
    Buttons b(true);
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, true, false, 0, 200));
    TEST_ASSERT_EQUAL(Buttons::Toggle, hold(b, false, false, 200, 400));
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, false, true, 400, 600));
    TEST_ASSERT_EQUAL(Buttons::Dim, hold(b, false, false, 600, 800));
    // A bounce of 20 ms is no tap, and neither is leaning on the button.
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, true, false, 800, 820));
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, false, false, 820, 1000));
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, false, true, 1000, 9000));
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, false, false, 9000, 9200));
}

static void test_reset_needs_both_buttons() {
    using core::Buttons;
    Buttons b(true);
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, false, true, 0, 3000));
    TEST_ASSERT_EQUAL_UINT32(0, b.resetHeldMs(3000));
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, true, true, 3000, 7900));
    TEST_ASSERT_TRUE(b.resetHeldMs(7900) > 4000);
    // Let go in time: no tap either.
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, true, false, 7900, 8200));
    TEST_ASSERT_EQUAL_UINT32(0, b.resetHeldMs(8200));
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, false, false, 8200, 8400));
    // Works across the wrap of millis().
    Buttons w(true);
    hold(w, true, true, (uint32_t)-2000, 3100);
    TEST_ASSERT_UINT32_WITHIN(50, 5100, w.resetHeldMs(3100));
}

static void test_board_with_one_button() {
    using core::Buttons;
    Buttons b(false);
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, true, true, 0, 200));
    TEST_ASSERT_EQUAL(Buttons::Toggle, hold(b, true, false, 200, 400));
    // Held until the countdown showed: letting go cancels it, nothing else.
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, false, true, 400, 1600));
    core::ResetCountdown countdown(5000);
    TEST_ASSERT_TRUE(countdown.show(b.resetHeldMs(1600), 1600) > 0);
    TEST_ASSERT_EQUAL(Buttons::None, hold(b, false, false, 1600, 1800));
}

static void test_reset_follows_a_countdown() {
    core::ResetCountdown c(5000);
    // The usual case: the display is looked after many times a second.
    TEST_ASSERT_EQUAL_INT(0, c.show(990, 10990));
    TEST_ASSERT_EQUAL_INT(4, c.show(1000, 11000));
    TEST_ASSERT_EQUAL_INT(3, c.show(2500, 12500));
    TEST_ASSERT_EQUAL_INT(1, c.show(4990, 14990));
    TEST_ASSERT_FALSE(c.due(4990, 14990));
    TEST_ASSERT_TRUE(c.due(5000, 15000));

    // The main loop stood still for the whole time: a countdown first.
    core::ResetCountdown late(5000);
    TEST_ASSERT_FALSE(late.due(8000, 20000));
    TEST_ASSERT_EQUAL_INT(4, late.show(8000, 20000));
    TEST_ASSERT_FALSE(late.due(11900, 23900));
    TEST_ASSERT_TRUE(late.due(12000, 24000));
}

static void test_reset_is_dropped_when_let_go() {
    core::ResetCountdown c(5000);
    TEST_ASSERT_FALSE(c.due(0, 9000));
    c.show(1000, 10000);
    TEST_ASSERT_FALSE(c.due(0, 14500));
    // Let go and pressed again while the main loop stood still: from the top.
    c.show(1000, 20000);
    TEST_ASSERT_FALSE(c.due(2000, 25000));
    TEST_ASSERT_EQUAL_INT(4, c.show(2000, 25000));
}

static void test_dim_button_goes_round() {
    int seen[5];
    int value = 230;
    for (int& s : seen) s = value = core::nextBrightness(value, 230);
    const int expected[] = {150, 80, 40, 15, 230};
    TEST_ASSERT_EQUAL_INT_ARRAY(expected, seen, 5);
    TEST_ASSERT_EQUAL_INT(80, core::nextBrightness(100, 230));
    TEST_ASSERT_EQUAL_INT(230, core::nextBrightness(5, 230));
    // At night the day's brightness is the most there is.
    TEST_ASSERT_EQUAL_INT(80, core::nextBrightness(15, 80));
    TEST_ASSERT_EQUAL_INT(40, core::nextBrightness(80, 80));
}

static void test_board_note_names_the_cause() {
    using core::BoardNote;
    core::BoardFacts f;
    TEST_ASSERT_TRUE(core::boardNote(f) == BoardNote::NoWifi);
    f.wifi = true;
    TEST_ASSERT_TRUE(core::boardNote(f) == BoardNote::NoStation);
    f.stations = 2;
    TEST_ASSERT_TRUE(core::boardNote(f) == BoardNote::OtherSource);
    f.usableStations = 1;
    TEST_ASSERT_TRUE(core::boardNote(f) == BoardNote::NoClock);
    f.clock = true;
    TEST_ASSERT_TRUE(core::boardNote(f) == BoardNote::Waiting);
    f.answered = true;
    TEST_ASSERT_TRUE(core::boardNote(f) == BoardNote::NoDepartures);
    f.failed = true;
    TEST_ASSERT_TRUE(core::boardNote(f) == BoardNote::Unreachable);
    f.anyProduct = false;
    TEST_ASSERT_TRUE(core::boardNote(f) == BoardNote::AllFiltered);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_epoch_reference_points);
    RUN_TEST(test_offset_is_applied_in_summer_and_winter);
    RUN_TEST(test_offset_crossing_midnight_and_year);
    RUN_TEST(test_accepted_variants);
    RUN_TEST(test_rejects_malformed);
    RUN_TEST(test_minutes_until);
    RUN_TEST(test_plausible_epoch);
    RUN_TEST(test_version_ordering);
    RUN_TEST(test_only_strictly_newer_is_an_update);
    RUN_TEST(test_host_allowlist);
    RUN_TEST(test_same_origin);
    RUN_TEST(test_trusted_origin_decision);
    RUN_TEST(test_release_tag_is_url_safe);
    RUN_TEST(test_digest_matches_hex);
    RUN_TEST(test_board_id_is_file_name_safe);
    RUN_TEST(test_image_for_this_board_is_accepted);
    RUN_TEST(test_image_for_another_board_is_refused);
    RUN_TEST(test_image_without_marker_is_not_firmware);
    RUN_TEST(test_image_names_its_board);
    RUN_TEST(test_image_head_is_collected_from_pieces);
    RUN_TEST(test_dimming_table_follows_the_eye);
    RUN_TEST(test_dimming_never_reorders_or_loses_a_level);
    RUN_TEST(test_dimming_keeps_two_steps_at_the_lowest_brightness);
    RUN_TEST(test_dimming_drops_no_colour_and_adds_no_channel);
    RUN_TEST(test_dimming_never_darkens_a_colour_when_brightness_rises);
    RUN_TEST(test_dimming_shows_a_dark_colour_in_its_own_hue);
    RUN_TEST(test_dimming_keeps_a_dark_blue_blue_and_apart_from_white);
    RUN_TEST(test_dimmed_colours_keep_their_hue);
    RUN_TEST(test_station_names_fold_to_ascii);
    RUN_TEST(test_night_runs_over_midnight);
    RUN_TEST(test_each_day_has_its_own_night);
    RUN_TEST(test_night_plan_text);
    RUN_TEST(test_switch_and_night_together);
    RUN_TEST(test_button_taps);
    RUN_TEST(test_reset_needs_both_buttons);
    RUN_TEST(test_board_with_one_button);
    RUN_TEST(test_reset_follows_a_countdown);
    RUN_TEST(test_reset_is_dropped_when_let_go);
    RUN_TEST(test_dim_button_goes_round);
    RUN_TEST(test_board_note_names_the_cause);
    return UNITY_END();
}
