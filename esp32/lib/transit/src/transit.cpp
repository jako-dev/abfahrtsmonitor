#include "transit.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core_time.h"

namespace transit {

namespace {

// MOTIS versions its endpoints individually; these are the ones Transitous
// documents for MOTIS 2 (openapi.yaml, tag v2.11.4).
const char MOTIS_STOPTIMES_PATH[] = "/api/v6/stoptimes";
const char MOTIS_GEOCODE_PATH[] = "/api/v1/geocode";

// Two copies of one train are believed to be the same if they end this close
// to each other: overlapping feeds place a terminus some metres apart (seen:
// 40 m). Kept small on purpose. Whole lines are shorter than a kilometre or
// two, and with a wider radius the two directions of such a line, leaving a
// stop in the same minute, would count as one (seen in Bern, bus 11, ends
// 1.7 km apart).
const double DUPLICATE_DEST_RADIUS_M = 200.0;

#ifdef TRANSIT_CUSTOM_HOST
#ifndef TRANSIT_CUSTOM_PATH
#define TRANSIT_CUSTOM_PATH ""
#endif
#ifndef TRANSIT_CUSTOM_LABEL
#define TRANSIT_CUSTOM_LABEL "Eigener Server"
#endif
#ifndef TRANSIT_CUSTOM_REFRESH_MS
#define TRANSIT_CUSTOM_REFRESH_MS 30000
#endif
#if defined(TRANSIT_CUSTOM_CREDIT) && defined(TRANSIT_CUSTOM_CREDIT_URL)
#define TRANSIT_CUSTOM_CREDIT_ROW TRANSIT_CUSTOM_CREDIT, TRANSIT_CUSTOM_CREDIT_URL
#else
#define TRANSIT_CUSTOM_CREDIT_ROW nullptr, nullptr
#endif
#endif

const Provider PROVIDERS[] = {
    {"v6.bvg.transport.rest", "", "BVG (Berlin)", Dialect::HafasRest, 30000, nullptr, nullptr, nullptr},
    {"v6.vbb.transport.rest", "", "VBB (Berlin + Brandenburg)", Dialect::HafasRest, 30000, nullptr,
     nullptr, nullptr},
    // Transitous is donated infrastructure (https://transitous.org/api/). Its
    // usage policy asks for a link to the source list wherever the data is
    // shown and for restraint with automated requests, hence the attribution
    // and the slow poll: every two minutes is 720 requests a day for one
    // station, the figure the policy names. And it does not allow commercial
    // use, which the note tells whoever picks it. The interval is set here
    // rather than inherited so that speeding up the other sources later does
    // not quietly speed this one up as well.
    {"api.transitous.org", "", "Transitous (europaweit)", Dialect::Motis, 120000,
     "Daten: Transitous / OpenStreetMap", "https://transitous.org/sources/",
     "Transitous ist ein ehrenamtlich betriebener Dienst und nur für nicht-kommerzielle "
     "Nutzung gedacht. Die Anzeige fragt hier nur alle zwei Minuten ab und zählt die "
     "Minuten dazwischen selbst herunter."},
#ifdef TRANSIT_CUSTOM_HOST
    // A MOTIS server of the build's own; see transit.h.
    {TRANSIT_CUSTOM_HOST, TRANSIT_CUSTOM_PATH, TRANSIT_CUSTOM_LABEL, Dialect::Motis,
     TRANSIT_CUSTOM_REFRESH_MS, TRANSIT_CUSTOM_CREDIT_ROW, nullptr},
#endif
};
const size_t PROVIDER_COUNT = sizeof(PROVIDERS) / sizeof(PROVIDERS[0]);

// One row per MOTIS transit mode: the product it is shown and filtered as,
// and whether it may be named in a request. Deprecated modes are still
// understood in answers but never asked for.
//
// Both directions are read from this one table, so a mode that is drawn under
// a product is also the one requested when that product is switched on.
struct ModeRow {
    const char* mode;
    const char* product;
    bool request;
};
const ModeRow MODES[] = {
    {"SUBURBAN", "suburban", true},
    {"SUBWAY", "subway", true},
    {"METRO", "subway", false},
    {"TRAM", "tram", true},
    {"FUNICULAR", "tram", true},
    {"CABLE_CAR", "tram", false},
    {"BUS", "bus", true},
    {"COACH", "bus", true},
    {"FERRY", "ferry", true},
    {"AERIAL_LIFT", "ferry", true},
    {"AREAL_LIFT", "ferry", false},
    {"HIGHSPEED_RAIL", "express", true},
    {"LONG_DISTANCE", "express", true},
    {"NIGHT_RAIL", "express", true},
    {"REGIONAL_RAIL", "regional", true},
    {"REGIONAL_FAST_RAIL", "regional", false},
    {"RAIL", "regional", false},
};

struct ProductRow {
    const char* product;
    bool Filters::*enabled;
};
const ProductRow PRODUCTS[] = {
    {"suburban", &Filters::suburban},
    {"subway", &Filters::subway},
    {"tram", &Filters::tram},
    {"bus", &Filters::bus},
    {"ferry", &Filters::ferry},
    {"express", &Filters::express},
    {"regional", &Filters::regional},
};

void appendInt(std::string& out, long long value) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%lld", value);
    out += buf;
}

void appendCoordinate(std::string& out, double value) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%.6f", value);
    out += buf;
}

// Inverse of core::daysFromCivil (Howard Hinnant's algorithm).
void civilFromDays(int64_t days, int* year, unsigned* month, unsigned* day) {
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const unsigned doe = (unsigned)(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *day = doy - (153 * mp + 2) / 5 + 1;
    *month = mp < 10 ? mp + 3 : mp - 9;
    *year = (int)yoe + (int)(era * 400) + (*month <= 2 ? 1 : 0);
}

// "2026-12-25T22:10:00Z" — MOTIS takes its start time as an ISO date-time.
std::string formatIsoUtc(int64_t epoch) {
    int64_t days = epoch / 86400;
    int64_t rest = epoch % 86400;
    if (rest < 0) {
        rest += 86400;
        days -= 1;
    }
    int year;
    unsigned month, day;
    civilFromDays(days, &year, &month, &day);
    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02u-%02uT%02d:%02d:%02dZ", year, month, day,
             (int)(rest / 3600), (int)(rest % 3600 / 60), (int)(rest % 60));
    return buf;
}

// The MOTIS modes for the products that are switched on, comma-separated.
std::string motisModes(const Filters& filters) {
    std::string modes;
    for (const ModeRow& row : MODES) {
        if (!row.request) continue;
        for (const ProductRow& product : PRODUCTS) {
            if (strcmp(product.product, row.product) != 0) continue;
            if (filters.*(product.enabled)) {
                if (!modes.empty()) modes += ',';
                modes += row.mode;
            }
        }
    }
    return modes;
}

// Copy `src` into `dst` as whole UTF-8 sequences: never more than `size - 1`
// bytes or `maxGlyphs` code points, never half a character. Surrounding
// spaces are dropped. Malformed bytes are skipped rather than copied, so
// whatever the feed sent, the result is valid to draw.
//
// Returns where reading stopped: at the terminating NUL when everything was
// taken, earlier when a limit cut the text short.
const char* copyText(char* dst, size_t size, const char* src, size_t maxGlyphs) {
    size_t used = 0;
    size_t glyphs = 0;
    if (src) {
        while (*src == ' ') src++;
        while (*src && glyphs < maxGlyphs) {
            const unsigned char lead = (unsigned char)*src;
            size_t length = 0;
            if (lead < 0x80) length = 1;
            else if ((lead & 0xE0) == 0xC0) length = 2;
            else if ((lead & 0xF0) == 0xE0) length = 3;
            else if ((lead & 0xF8) == 0xF0) length = 4;

            bool whole = length > 0;
            // Stops at the first byte that is not a continuation, which a
            // terminating NUL is — so this never reads past the string.
            for (size_t i = 1; whole && i < length; i++) {
                if (((unsigned char)src[i] & 0xC0) != 0x80) whole = false;
            }
            if (!whole) {
                src++;
                continue;
            }
            if (used + length >= size) break;
            memcpy(dst + used, src, length);
            used += length;
            src += length;
            glyphs++;
        }
    }
    while (used > 0 && dst[used - 1] == ' ') used--;
    dst[used] = '\0';
    return src ? src : "";
}

// The label for the badge: at most LINE_MAX_GLYPHS characters. A name that
// is longer loses whole words, never part of one: "ICE 10056" cut to nine
// characters would read "ICE 1005", which is another train. Only a single
// word that is too long by itself is cut inside.
void copyLabel(char* dst, size_t size, const char* src) {
    const char* rest = copyText(dst, size, src, LINE_MAX_GLYPHS);
    if (*rest == '\0' || *rest == ' ') return;
    // Stopped right behind a space: the last word in `dst` is complete.
    if (src && rest > src && rest[-1] == ' ') return;
    // Only bytes that would not have been drawn are left: nothing was cut.
    char next[5];
    copyText(next, sizeof(next), rest, 1);
    if (!*next) return;
    char* space = strrchr(dst, ' ');
    if (!space) return;
    while (space > dst && *(space - 1) == ' ') space--;
    *space = '\0';
}

const char* firstNonEmpty(const char* a, const char* b, const char* c, const char* d) {
    if (a && *a) return a;
    if (b && *b) return b;
    if (c && *c) return c;
    if (d && *d) return d;
    return "";
}

// "RE 1" and "re1" are the same line.
bool sameLine(const char* a, const char* b) {
    for (;;) {
        while (*a == ' ') a++;
        while (*b == ' ') b++;
        if (!*a || !*b) return !*a && !*b;
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++;
        b++;
    }
}

// The digits of a train number ("R 670", "073824" -> 670, 73824); 0 if there
// are none or more than fit.
uint32_t runNumberOf(const char* text) {
    uint32_t number = 0;
    int digits = 0;
    for (; text && *text; text++) {
        if (*text < '0' || *text > '9') continue;
        if (number == 0 && *text == '0') continue;  // leading zeros
        if (++digits > 9) return 0;
        number = number * 10 + (uint32_t)(*text - '0');
    }
    return number;
}

// The letters of a train number, as a tag to compare: "TL322100" and
// "SE322100" are two operators' trains with the same digits. 0 if there are
// no letters; case and spacing do not matter ("RE 73824", "re73824").
uint16_t runTagOf(const char* text) {
    uint32_t hash = 2166136261u;
    bool any = false;
    for (; text && *text; text++) {
        const unsigned char c = (unsigned char)*text;
        if (!isalpha(c)) continue;
        any = true;
        hash = (hash ^ (uint32_t)toupper(c)) * 16777619u;
    }
    if (!any) return 0;
    const uint16_t tag = (uint16_t)(hash ^ (hash >> 16));
    return tag ? tag : 1;
}

// Short numbers are not train numbers: bus feeds put block or course numbers
// here, and "12" at 22:07 can well be two different buses.
const uint32_t MIN_RUN_NUMBER = 100;

bool isRail(const char* product) {
    return strcmp(product, "suburban") == 0 || strcmp(product, "regional") == 0 ||
           strcmp(product, "express") == 0;
}

// Do both run to the same place? By the name on the front, or by where the
// run ends. Two feeds rarely agree on both.
bool sameDestination(const Departure& a, const Departure& b) {
    if (a.direction[0] != '\0' && strcmp(a.direction, b.direction) == 0) return true;
    if (hasPosition(a.destLat, a.destLon) && hasPosition(b.destLat, b.destLon)) {
        return distanceMeters(a.destLat, a.destLon, b.destLat, b.destLon) < DUPLICATE_DEST_RADIUS_M;
    }
    return false;
}

// A train number is the same in every feed that carries the train, even
// where they disagree about everything else: seen in Prague, where the
// city's feed ends each run at the edge of its zone and files an "Ex3" under
// "R19". That only holds for trains. A bus's or a tram's number is its
// operator's own, so there the line has to agree as well.
//
// The letters in front of the number are weaker evidence, in both
// directions. Two operators number alike ("TL322100" to Brighton,
// "SE322100" to Dartford), and two countries name one train's category
// differently ("RJX 267" and "xpress 267", both to Budapest-Keleti). So
// where the letters differ, the destination decides.
bool sameRun(const Departure& a, const Departure& b) {
    if (a.runNumber < MIN_RUN_NUMBER || a.runNumber != b.runNumber) return false;
    if (a.runTag != 0 && b.runTag != 0 && a.runTag != b.runTag && !sameDestination(a, b)) return false;
    if (isRail(a.product) && isRail(b.product)) return true;
    return sameLine(a.line, b.line);
}

bool sameDeparture(const Departure& a, const Departure& b) {
    // The timetable is what two feeds agree on; their real-time may differ.
    const int64_t timeA = a.plannedWhen ? a.plannedWhen : a.when;
    const int64_t timeB = b.plannedWhen ? b.plannedWhen : b.when;
    if (timeA != timeB) return false;

    if (sameRun(a, b)) return true;

    if (!sameLine(a.line, b.line)) return false;
    if (strcmp(a.direction, b.direction) == 0) return true;
    return sameDestination(a, b);
}

bool containsIgnoreCase(const char* haystack, const char* needle) {
    const size_t length = strlen(needle);
    if (length == 0) return true;
    for (; *haystack; haystack++) {
        size_t i = 0;
        while (i < length && haystack[i] &&
               tolower((unsigned char)haystack[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == length) return true;
    }
    return false;
}

void clear(Departure& departure) {
    departure.line[0] = '\0';
    departure.direction[0] = '\0';
    departure.product[0] = '\0';
    departure.when = 0;
    departure.plannedWhen = 0;
    departure.delaySeconds = 0;
    departure.cancelled = false;
    departure.realTime = false;
    departure.bareNumber = false;
    departure.destLat = NAN;
    departure.destLon = NAN;
    departure.runNumber = 0;
    departure.runTag = 0;
    departure.station = 0;
    departure.walkMinutes = 0;
}

bool isNumber(const char* text) {
    if (*text == '\0') return false;
    for (; *text; text++) {
        if (*text < '0' || *text > '9') return false;
    }
    return true;
}

bool readTime(JsonVariantConst value, int64_t* out) {
    const char* text = value | (const char*)nullptr;
    return text && core::parseIso8601(text, out);
}

bool fromHafas(JsonObjectConst item, Departure& out) {
    clear(out);

    // `when` is null for a cancelled departure; the timetable still says when
    // it would have left.
    const bool hasPlanned = readTime(item["plannedWhen"], &out.plannedWhen);
    if (!readTime(item["when"], &out.when)) {
        if (!hasPlanned) return false;
        out.when = out.plannedWhen;
    }

    JsonObjectConst line = item["line"];
    copyLabel(out.line, sizeof(out.line), line["name"] | "");
    copyText(out.direction, sizeof(out.direction), item["direction"] | "", SIZE_MAX);
    copyText(out.product, sizeof(out.product), line["product"] | "", SIZE_MAX);
    // FlixTrain runs under nothing but its train number here ("1801"). (In
    // Transitous a bare number is a line: "10" for the ICE line 10.)
    out.bareNumber = strcmp(out.product, "express") == 0 && isNumber(out.line);
    out.cancelled = item["cancelled"] | false;
    out.realTime = !item["delay"].isNull();
    out.delaySeconds = item["delay"] | 0;
    return true;
}

bool fromMotis(JsonObjectConst item, Departure& out) {
    clear(out);

    JsonObjectConst place = item["place"];
    const bool hasPlanned = readTime(place["scheduledDeparture"], &out.plannedWhen);
    if (!readTime(place["departure"], &out.when)) {
        if (!hasPlanned) return false;
        out.when = out.plannedWhen;
    }

    // The route's short name is the label on the vehicle ("RE1"). displayName
    // can carry the run number as well ("RE1 (73824)"), which is noise on a
    // badge, so it only stands in when there is no short name.
    copyLabel(out.line, sizeof(out.line),
              firstNonEmpty(item["routeShortName"] | "", item["displayName"] | "",
                            item["tripShortName"] | "", item["routeLongName"] | ""));

    JsonObjectConst tripTo = item["tripTo"];
    copyText(out.direction, sizeof(out.direction),
             firstNonEmpty(item["headsign"] | "", tripTo["name"] | "", nullptr, nullptr), SIZE_MAX);
    copyText(out.product, sizeof(out.product), productForMode(item["mode"] | ""), SIZE_MAX);

    out.cancelled = (item["cancelled"] | false) || (item["tripCancelled"] | false) ||
                    (place["cancelled"] | false);
    out.realTime = item["realTime"] | false;
    if (out.cancelled && hasPlanned) {
        // A cancelled run is the one in the timetable. Feeds keep predicting
        // a time for it anyway — seen: a train two hours behind schedule,
        // then cancelled, still listed as "leaving now". By its timetable
        // time it sorts where a rider looks for it, and drops off the board
        // once that has passed. (transport.rest does the same: `when` is
        // null for a cancelled departure.)
        out.when = out.plannedWhen;
    } else if (out.realTime && hasPlanned) {
        const int64_t delay = out.when - out.plannedWhen;
        // A feed that pairs a real-time stamp with an unrelated schedule
        // entry produces absurd values; a day is beyond any real delay.
        if (delay > -86400 && delay < 86400) out.delaySeconds = (int32_t)delay;
    }
    out.destLat = tripTo["lat"] | (float)NAN;
    out.destLon = tripTo["lon"] | (float)NAN;
    out.runNumber = runNumberOf(item["tripShortName"] | "");
    out.runTag = runTagOf(item["tripShortName"] | "");
    return true;
}

}  // namespace

// ===== Providers =====

size_t providerCount() { return PROVIDER_COUNT; }

const Provider& providerAt(size_t index) {
    return PROVIDERS[index < PROVIDER_COUNT ? index : 0];
}

const Provider* findProvider(const char* host) {
    if (!host) return nullptr;
    for (const Provider& provider : PROVIDERS) {
        if (strcmp(provider.host, host) == 0) return &provider;
    }
    return nullptr;
}

const Provider& defaultProvider() { return PROVIDERS[0]; }

// ===== Stations =====

bool hasPosition(float lat, float lon) {
    return !isnan(lat) && !isnan(lon) && lat >= -90.0f && lat <= 90.0f &&
           lon >= -180.0f && lon <= 180.0f;
}

bool idFitsDialect(const char* id, Dialect dialect) {
    if (!id || !*id) return false;
    bool numeric = true;
    for (const char* p = id; *p; p++) {
        if (!isdigit((unsigned char)*p)) {
            numeric = false;
            break;
        }
    }
    return dialect == Dialect::HafasRest ? numeric : !numeric;
}

double distanceMeters(double lat1, double lon1, double lat2, double lon2) {
    // Equirectangular approximation: exact enough over the few kilometres
    // this is used for, and no trigonometry beyond one cosine.
    const double radians = 3.14159265358979323846 / 180.0;
    const double x = (lon2 - lon1) * radians * cos((lat1 + lat2) / 2.0 * radians);
    const double y = (lat2 - lat1) * radians;
    return sqrt(x * x + y * y) * 6371000.0;
}

// ===== Requests =====

std::string urlEncode(const char* text) {
    std::string out;
    if (!text) return out;
    for (const char* p = text; *p; p++) {
        const unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            char buf[4];
            snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

std::string stationSearchUrl(const Provider& provider, const char* query, int maxResults,
                             float nearLat, float nearLon) {
    std::string url = "https://";
    url += provider.host;
    url += provider.pathPrefix;

    if (provider.dialect == Dialect::Motis) {
        url += MOTIS_GEOCODE_PATH;
        url += "?text=";
        url += urlEncode(query);
        url += "&language=de&type=STOP&numResults=";
        appendInt(url, maxResults);
        if (hasPosition(nearLat, nearLon)) {
            url += "&place=";
            appendCoordinate(url, nearLat);
            url += ',';
            appendCoordinate(url, nearLon);
        }
        return url;
    }

    url += "/locations?query=";
    url += urlEncode(query);
    url += "&results=";
    appendInt(url, maxResults);
    url += "&stops=true&addresses=false&poi=false&linesOfStops=false&pretty=false&language=de";
    return url;
}

std::string departuresUrl(const Provider& provider, const char* stationId, float lat, float lon,
                          const Filters& filters, int count, int64_t fromEpoch, int windowMinutes,
                          StopLookup lookup) {
    if (!filters.any()) return std::string();

    std::string url = "https://";
    url += provider.host;
    url += provider.pathPrefix;

    if (provider.dialect == Dialect::Motis) {
        url += MOTIS_STOPTIMES_PATH;
        if (lookup == StopLookup::ByPosition) {
            if (!hasPosition(lat, lon)) return std::string();
            url += "?center=";
            appendCoordinate(url, lat);
            url += ',';
            appendCoordinate(url, lon);
            url += "&radius=";
            appendInt(url, POSITION_LOOKUP_RADIUS_M);
        } else {
            url += "?stopId=";
            url += urlEncode(stationId);
        }
        // `n` is a minimum — MOTIS returns everything leaving in the same
        // minute as the n-th — so the caller still has to cap what it keeps.
        // No `window`: with one, a busy station answers with every departure
        // inside it, however many that is.
        url += "&arriveBy=false&n=";
        appendInt(url, count);
        url += "&language=de&withAlerts=false";
        if (fromEpoch > 0) {
            url += "&time=";
            url += urlEncode(formatIsoUtc(fromEpoch).c_str());
        }
        // Only narrow by mode when something is actually switched off;
        // without the parameter MOTIS returns every transit mode, including
        // the few this table has no product for.
        if (!filters.all()) {
            url += "&mode=";
            url += motisModes(filters);
        }
        return url;
    }

    if (lookup != StopLookup::ById) return std::string();

    url += "/stops/";
    url += urlEncode(stationId);
    url += "/departures?duration=";
    appendInt(url, windowMinutes);
    url += "&results=";
    appendInt(url, count);
    url += "&remarks=false&pretty=false&language=de";
    if (fromEpoch > 0) {
        url += "&when=";
        appendInt(url, fromEpoch);  // transport.rest reads a bare number as Unix time
    }
    for (const ProductRow& product : PRODUCTS) {
        url += '&';
        url += product.product;
        url += filters.*(product.enabled) ? "=true" : "=false";
    }
    return url;
}

// ===== Departures =====

const char* productForMode(const char* mode) {
    if (!mode) return "";
    for (const ModeRow& row : MODES) {
        if (strcmp(row.mode, mode) == 0) return row.product;
    }
    return "";
}

void departureFilter(Dialect dialect, JsonDocument& filter) {
    JsonObject item = filter.to<JsonObject>();
    if (dialect == Dialect::Motis) {
        item["place"]["departure"] = true;
        item["place"]["scheduledDeparture"] = true;
        item["place"]["cancelled"] = true;
        item["mode"] = true;
        item["realTime"] = true;
        item["headsign"] = true;
        item["tripTo"]["name"] = true;
        item["tripTo"]["lat"] = true;
        item["tripTo"]["lon"] = true;
        item["routeShortName"] = true;
        item["displayName"] = true;
        item["tripShortName"] = true;
        item["routeLongName"] = true;
        item["cancelled"] = true;
        item["tripCancelled"] = true;
        return;
    }

    item["direction"] = true;
    item["when"] = true;
    item["plannedWhen"] = true;
    item["cancelled"] = true;
    item["delay"] = true;
    item["line"]["name"] = true;
    item["line"]["product"] = true;
}

bool parseDeparture(Dialect dialect, JsonObjectConst item, Departure& out) {
    return dialect == Dialect::Motis ? fromMotis(item, out) : fromHafas(item, out);
}

const char* departureListKey(Dialect dialect) {
    return dialect == Dialect::Motis ? "\"stopTimes\"" : "\"departures\"";
}

// ===== What a station shows =====

namespace {

// Calls visit(first, firstLength, second, secondLength) for every row of
// "first<TAB>second<NEWLINE>..." until it returns true; returns whether it
// did. `second` is empty when a row has no tab.
template <typename TVisitor>
bool anyRow(const std::string& text, TVisitor visit) {
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        size_t tab = text.find('\t', start);
        if (tab == std::string::npos || tab > end) tab = end;
        const size_t second = tab < end ? tab + 1 : end;
        if (tab > start && visit(text.data() + start, tab - start, text.data() + second, end - second)) {
            return true;
        }
        start = end + 1;
    }
    return false;
}

bool sameText(const char* a, size_t length, const char* b) {
    return strlen(b) == length && memcmp(a, b, length) == 0;
}

bool isText(const char* text, size_t maxLength) {
    if (!text || strlen(text) > maxLength) return false;
    for (const char* p = text; *p; p++) {
        if ((unsigned char)*p < 0x20 && *p != '\t' && *p != '\n') return false;
    }
    return true;
}

// Cuts "Pankow<TAB>subway" at its last tab: `*length` becomes that of the
// first part. Returns the second part, empty if there is none.
const char* cutProduct(const char* text, size_t* length, size_t* productLength) {
    for (size_t i = *length; i > 0; i--) {
        if (text[i - 1] != '\t') continue;
        *productLength = *length - i;
        *length = i - 1;
        return text + i;
    }
    *productLength = 0;
    return text + *length;
}

// A tram 1 and a bus 1 at the same stop are two lines. Where either side does
// not say what it is, the name decides.
bool sameProduct(const char* product, size_t length, const Departure& departure) {
    return length == 0 || departure.product[0] == '\0' || sameText(product, length, departure.product);
}

// What the filter calls the line of a departure: the label, but for a
// long-distance train that has its number in it, its kind.
std::string filterName(const Departure& departure) {
    if (departure.bareNumber) return "Weitere Fernz\xC3\xBCge";
    const char* space = strchr(departure.line, ' ');
    if (strcmp(departure.product, "express") == 0 && space && space != departure.line &&
        isNumber(space + 1)) {
        return std::string(departure.line, space - departure.line);
    }
    return departure.line;
}

}  // namespace

bool StationFilter::shows(const Departure& departure) const {
    if (empty()) return true;
    const std::string name = filterName(departure);
    if (!lines.empty() &&
        !anyRow(lines, [&](const char* line, size_t lineLength, const char* product, size_t productLength) {
            return sameText(line, lineLength, name.c_str()) &&
                   sameProduct(product, productLength, departure);
        })) {
        return false;
    }
    return !anyRow(hidden, [&](const char* line, size_t lineLength, const char* to, size_t toLength) {
        size_t productLength;
        const char* product = cutProduct(to, &toLength, &productLength);
        return sameText(line, lineLength, name.c_str()) && sameText(to, toLength, departure.direction) &&
               sameProduct(product, productLength, departure);
    });
}

Filters StationFilter::narrow(const Filters& base) const {
    if (lines.empty()) return base;
    Filters wanted;
    for (const ProductRow& product : PRODUCTS) wanted.*(product.enabled) = false;
    const bool unknown = anyRow(lines, [&](const char*, size_t, const char* name, size_t length) {
        for (const ProductRow& product : PRODUCTS) {
            if (!sameText(name, length, product.product)) continue;
            wanted.*(product.enabled) = base.*(product.enabled);
            return false;
        }
        return true;  // no product on record, or one this firmware does not know
    });
    return unknown ? base : wanted;
}

bool isValidStationFilter(const char* lines, const char* hidden) {
    if (!isText(lines, FILTER_LINES_MAX) || !isText(hidden, FILTER_HIDDEN_MAX)) return false;
    size_t chosen = 0;
    if (anyRow(lines, [&](const char*, size_t line, const char*, size_t product) {
            chosen++;
            return line >= LINE_BYTES || product >= PRODUCT_BYTES;
        })) {
        return false;
    }
    // Text without a line in it would be a choice that nothing fits.
    if (lines[0] != '\0' && chosen == 0) return false;
    return !anyRow(hidden, [](const char*, size_t line, const char* to, size_t toLength) {
        size_t productLength;
        cutProduct(to, &toLength, &productLength);
        return line >= LINE_BYTES || toLength >= DIRECTION_BYTES || productLength >= PRODUCT_BYTES;
    });
}

void LineCollector::add(const Departure& departure) {
    if (departure.line[0] == '\0') return;
    const std::string name = filterName(departure);
    Line* line = nullptr;
    for (Line& known : lines_) {
        if (known.name == name && known.product == departure.product) {
            line = &known;
            break;
        }
    }
    if (!line) {
        if (lines_.size() >= MAX_LINES) return;
        lines_.push_back(Line{name, departure.product, {}});
        line = &lines_.back();
    }
    if (departure.direction[0] == '\0' || line->directions.size() >= MAX_DIRECTIONS) return;
    for (const std::string& known : line->directions) {
        if (known == departure.direction) return;
    }
    line->directions.push_back(departure.direction);
}

void LineCollector::write(JsonDocument& out) const {
    JsonArray list = out.to<JsonArray>();
    for (const Line& line : lines_) {
        JsonObject entry = list.add<JsonObject>();
        entry["line"] = line.name;
        entry["product"] = line.product;
        JsonArray directions = entry["directions"].to<JsonArray>();
        for (const std::string& direction : line.directions) directions.add(direction);
    }
}

size_t dedupeDepartures(Departure* list, size_t count) {
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        bool duplicate = false;
        for (size_t j = 0; j < kept; j++) {
            if (!sameDeparture(list[j], list[i])) continue;
            // Keep the copy that knows about delays and cancellations, in the
            // position the first one held.
            if (list[i].realTime && !list[j].realTime) list[j] = list[i];
            duplicate = true;
            break;
        }
        if (!duplicate) {
            if (kept != i) list[kept] = list[i];
            kept++;
        }
    }
    return kept;
}

size_t insertByTime(Departure* list, size_t count, size_t capacity, const Departure& item) {
    if (capacity == 0) return 0;
    if (count > capacity) count = capacity;

    // After everything that leaves at the same time or earlier, so that
    // departures in the same minute stay in the order they were added.
    size_t position = count;
    while (position > 0 && list[position - 1].when > item.when) position--;
    if (position >= capacity) return count;  // later than all of a full list

    const size_t last = count < capacity ? count : capacity - 1;
    for (size_t i = last; i > position; i--) list[i] = list[i - 1];
    list[position] = item;
    return count < capacity ? count + 1 : capacity;
}

size_t selectBoard(const Departure* pool, size_t count, int64_t now, int perStation,
                   int32_t departedGraceSeconds, uint8_t* picked, size_t capacity) {
    size_t taken[BOARD_STATIONS_MAX] = {};
    size_t chosen = 0;
    for (size_t i = 0; i < count && chosen < capacity && i <= UINT8_MAX; i++) {
        const Departure& departure = pool[i];
        if (departure.when < now - departedGraceSeconds) continue;
        // Same rule as "fewer whole minutes left than the walk takes".
        if (departure.walkMinutes > 0 && departure.when - now < (int64_t)departure.walkMinutes * 60) {
            continue;
        }
        const size_t station =
            departure.station < BOARD_STATIONS_MAX ? departure.station : BOARD_STATIONS_MAX - 1;
        if (perStation >= 0 && taken[station] >= (size_t)perStation) continue;
        taken[station]++;
        picked[chosen++] = (uint8_t)i;
    }
    return chosen;
}

// ===== Station search =====

void stationSearchFilter(Dialect dialect, JsonDocument& filter) {
    JsonObject item = filter.add<JsonObject>();
    item["type"] = true;
    item["id"] = true;
    item["name"] = true;
    if (dialect == Dialect::Motis) {
        item["lat"] = true;
        item["lon"] = true;
        JsonObject area = item["areas"].add<JsonObject>();
        area["name"] = true;
        area["default"] = true;
    } else {
        item["location"]["latitude"] = true;
        item["location"]["longitude"] = true;
    }
}

size_t normalizeStations(Dialect dialect, const JsonDocument& raw, JsonDocument& out, size_t maxResults) {
    const bool motis = dialect == Dialect::Motis;
    JsonArray stations = out.to<JsonArray>();
    size_t count = 0;

    for (JsonObjectConst item : raw.as<JsonArrayConst>()) {
        if (count >= maxResults) break;

        const char* type = item["type"] | "";
        const bool isStop = motis ? strcmp(type, "STOP") == 0
                                  : (strcmp(type, "stop") == 0 || strcmp(type, "station") == 0);
        const char* id = item["id"] | "";
        const char* name = item["name"] | "";
        // An ID from the wrong vocabulary would be saved and then never load.
        if (!isStop || !*name || !idFitsDialect(id, dialect)) continue;

        JsonObject station = stations.add<JsonObject>();
        station["type"] = "stop";
        station["id"] = id;
        station["name"] = name;

        const char* detail = "";
        if (motis) {
            for (JsonObjectConst area : item["areas"].as<JsonArrayConst>()) {
                if (area["default"] | false) {
                    detail = area["name"] | "";
                    break;
                }
            }
            if (containsIgnoreCase(name, detail)) detail = "";
        }
        station["detail"] = detail;

        const float lat = motis ? (item["lat"] | (float)NAN) : (item["location"]["latitude"] | (float)NAN);
        const float lon = motis ? (item["lon"] | (float)NAN) : (item["location"]["longitude"] | (float)NAN);
        if (hasPosition(lat, lon)) {
            station["lat"] = lat;
            station["lon"] = lon;
        }
        count++;
    }
    return count;
}

int pickCounterpart(JsonArrayConst stations, float lat, float lon) {
    const bool known = hasPosition(lat, lon);
    int index = 0;
    for (JsonObjectConst station : stations) {
        if (!known) return index;
        const float hitLat = station["lat"] | (float)NAN;
        const float hitLon = station["lon"] | (float)NAN;
        if (hasPosition(hitLat, hitLon) &&
            distanceMeters(lat, lon, hitLat, hitLon) <= COUNTERPART_RADIUS_M) {
            return index;
        }
        index++;
    }
    return -1;
}

}  // namespace transit
