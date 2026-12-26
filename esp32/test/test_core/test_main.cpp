// Host-side unit tests for the pure helpers in lib/core.
// Run with:  pio test -e native
#include <unity.h>

#include "core_http.h"
#include "core_manifest.h"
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
    RUN_TEST(test_station_names_fold_to_ascii);
    return UNITY_END();
}
