// Host-side unit tests for lib/transit: the provider table, the request URLs
// and the reading of both services' answers, against recorded responses.
// Run with:  pio test -e native
#include <unity.h>

#include <math.h>
#include <string.h>
#include <string>

#include "core_time.h"
#include "fixtures.h"
#include "transit.h"

using transit::Departure;
using transit::Dialect;
using transit::Filters;
using transit::Provider;
using transit::StopLookup;

void setUp() {}
void tearDown() {}

static int64_t epoch(const char* text) {
    int64_t out = 0;
    TEST_ASSERT_TRUE_MESSAGE(core::parseIso8601(text, &out), text);
    return out;
}

static const Provider& provider(const char* host) {
    const Provider* found = transit::findProvider(host);
    TEST_ASSERT_NOT_NULL_MESSAGE(found, host);
    return *found;
}

static bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

// A string read the way main.cpp reads a socket: byte by byte, once.
struct TextReader {
    const char* text;
    size_t taken = 0;
    int read() {
        if (!text[taken]) return -1;
        return (unsigned char)text[taken++];
    }
    size_t readBytes(char* buffer, size_t length) {
        size_t n = 0;
        for (; n < length && text[taken]; n++) buffer[n] = text[taken++];
        return n;
    }
};

static size_t parseDepartures(Dialect dialect, const char* json, Departure* out, size_t capacity) {
    TextReader reader{json};
    size_t count = 0;
    const transit::ReadResult result = transit::readDepartures(dialect, reader, [&](const Departure& d) {
        if (count == capacity) return false;
        out[count++] = d;
        return true;
    });
    TEST_ASSERT_TRUE(result != transit::ReadResult::Malformed);
    return count;
}

// ===== Providers =====

static void test_provider_table() {
    TEST_ASSERT_EQUAL_STRING("v6.bvg.transport.rest", transit::defaultProvider().host);
    TEST_ASSERT_TRUE(transit::providerCount() >= 3);

    const Provider& bvg = provider("v6.bvg.transport.rest");
    TEST_ASSERT_TRUE(bvg.dialect == Dialect::HafasRest);
    TEST_ASSERT_NULL(bvg.attributionUrl);

    const Provider& vbb = provider("v6.vbb.transport.rest");
    TEST_ASSERT_TRUE(vbb.dialect == Dialect::HafasRest);

    const Provider& transitous = provider("api.transitous.org");
    TEST_ASSERT_TRUE(transitous.dialect == Dialect::Motis);
    // Its usage policy asks for the link and for restraint with polling.
    TEST_ASSERT_EQUAL_STRING("https://transitous.org/sources/", transitous.attributionUrl);
    TEST_ASSERT_NOT_NULL(transitous.attributionText);
    // ...and it is not for commercial use, which the page says before it is chosen.
    TEST_ASSERT_NOT_NULL(transitous.note);
    TEST_ASSERT_NOT_NULL(strstr(transitous.note, "nicht-kommerzielle"));
    TEST_ASSERT_NULL(bvg.note);
    // Every two minutes is 720 requests a day for one station — the figure
    // its policy names. Asking more often needs their agreement first.
    TEST_ASSERT_TRUE(transitous.refreshMs >= 120000);
    TEST_ASSERT_TRUE(bvg.refreshMs >= 30000);
    TEST_ASSERT_EQUAL_STRING("", transitous.pathPrefix);
    TEST_ASSERT_EQUAL_STRING("", bvg.pathPrefix);
}

// The service's address is data, not code: the same requests go to any other
// MOTIS server, wherever on its host the API is mounted.
static void test_another_motis_server_is_one_table_row() {
    const Provider own = {"motis.example.org", "/transit", "Eigener Server", Dialect::Motis,
                          30000, nullptr, nullptr, nullptr};

    TEST_ASSERT_EQUAL_STRING(
        "https://motis.example.org/transit/api/v1/geocode?text=Hauptbahnhof&language=de&type=STOP&numResults=6",
        transit::stationSearchUrl(own, "Hauptbahnhof", 6, NAN, NAN).c_str());

    Filters filters;
    const std::string board = transit::departuresUrl(own, "de-DELFI_de:11000:900100003", NAN, NAN, filters,
                                                     6, 0, 30);
    TEST_ASSERT_TRUE_MESSAGE(
        board.rfind("https://motis.example.org/transit/api/v6/stoptimes?stopId=de-DELFI_de%3A11000%3A900100003", 0) == 0,
        board.c_str());

    const std::string near = transit::departuresUrl(own, "", 52.5f, 13.4f, filters, 6, 0, 30,
                                                    transit::StopLookup::ByPosition);
    TEST_ASSERT_TRUE_MESSAGE(near.rfind("https://motis.example.org/transit/api/v6/stoptimes?center=", 0) == 0,
                             near.c_str());
}

static void test_unknown_hosts_are_refused() {
    TEST_ASSERT_NULL(transit::findProvider("example.org"));
    TEST_ASSERT_NULL(transit::findProvider(""));
    TEST_ASSERT_NULL(transit::findProvider(nullptr));
    // A prefix or a suffix of a known host is still not that host.
    TEST_ASSERT_NULL(transit::findProvider("api.transitous.org.example.org"));
    TEST_ASSERT_NULL(transit::findProvider("transitous.org"));
}

static void test_station_ids_belong_to_one_dialect() {
    TEST_ASSERT_TRUE(transit::idFitsDialect("900100003", Dialect::HafasRest));
    TEST_ASSERT_FALSE(transit::idFitsDialect("900100003", Dialect::Motis));
    TEST_ASSERT_TRUE(transit::idFitsDialect("de-DELFI_de:11000:900100003:1", Dialect::Motis));
    TEST_ASSERT_FALSE(transit::idFitsDialect("de-DELFI_de:11000:900100003:1", Dialect::HafasRest));
    TEST_ASSERT_FALSE(transit::idFitsDialect("", Dialect::HafasRest));
    TEST_ASSERT_FALSE(transit::idFitsDialect("", Dialect::Motis));
    TEST_ASSERT_FALSE(transit::idFitsDialect(nullptr, Dialect::Motis));
}

// ===== Requests =====

static void test_url_encoding() {
    TEST_ASSERT_EQUAL_STRING("S%2BU%20Alexanderplatz", transit::urlEncode("S+U Alexanderplatz").c_str());
    TEST_ASSERT_EQUAL_STRING("de-DELFI_de%3A11000%3A900100003", transit::urlEncode("de-DELFI_de:11000:900100003").c_str());
    TEST_ASSERT_EQUAL_STRING("K%C3%B6ln", transit::urlEncode("K\xC3\xB6ln").c_str());
    TEST_ASSERT_EQUAL_STRING("a%26b%3Dc%23d%2Fe%3F", transit::urlEncode("a&b=c#d/e?").c_str());
    TEST_ASSERT_EQUAL_STRING("", transit::urlEncode(nullptr).c_str());
}

static void test_station_search_urls() {
    const std::string hafas = transit::stationSearchUrl(provider("v6.vbb.transport.rest"), "Zoo & Co", 5, NAN, NAN);
    TEST_ASSERT_EQUAL_STRING(
        "https://v6.vbb.transport.rest/locations?query=Zoo%20%26%20Co&results=5"
        "&stops=true&addresses=false&poi=false&linesOfStops=false&pretty=false&language=de",
        hafas.c_str());

    const std::string motis = transit::stationSearchUrl(provider("api.transitous.org"), "Hauptbahnhof", 6, NAN, NAN);
    TEST_ASSERT_EQUAL_STRING(
        "https://api.transitous.org/api/v1/geocode?text=Hauptbahnhof&language=de&type=STOP&numResults=6",
        motis.c_str());

    // A known position biases MOTIS towards it.
    const std::string biased = transit::stationSearchUrl(provider("api.transitous.org"), "Hauptbahnhof", 6,
                                                         52.5251f, 13.3694f);
    TEST_ASSERT_TRUE_MESSAGE(contains(biased, "&place=52.525"), biased.c_str());
    TEST_ASSERT_TRUE_MESSAGE(contains(biased, ",13.369"), biased.c_str());
}

static void test_hafas_departures_url() {
    Filters filters;
    filters.bus = false;
    filters.ferry = false;
    const std::string url = transit::departuresUrl(provider("v6.bvg.transport.rest"), "900100003", NAN, NAN,
                                                   filters, 6, 1798236600, 30);
    TEST_ASSERT_EQUAL_STRING(
        "https://v6.bvg.transport.rest/stops/900100003/departures?duration=30&results=6"
        "&remarks=false&pretty=false&language=de&when=1798236600"
        "&suburban=true&subway=true&tram=true&bus=false&ferry=false&express=true&regional=true",
        url.c_str());

    // Without a start time the service's own "now" applies.
    const std::string now = transit::departuresUrl(provider("v6.bvg.transport.rest"), "900100003", NAN, NAN,
                                                   Filters(), 3, 0, 30);
    TEST_ASSERT_FALSE(contains(now, "when="));

    // transport.rest has no lookup by coordinate.
    TEST_ASSERT_EQUAL_STRING("", transit::departuresUrl(provider("v6.bvg.transport.rest"), "900100003",
                                                        52.52f, 13.41f, Filters(), 3, 0, 30,
                                                        StopLookup::ByPosition).c_str());
}

static void test_motis_departures_url() {
    const Provider& transitous = provider("api.transitous.org");

    const std::string plain = transit::departuresUrl(transitous, "de-DELFI_de:11000:900100003:1", NAN, NAN,
                                                     Filters(), 6, 0, 30);
    TEST_ASSERT_EQUAL_STRING(
        "https://api.transitous.org/api/v6/stoptimes?stopId=de-DELFI_de%3A11000%3A900100003%3A1"
        "&arriveBy=false&n=6&language=de&withAlerts=false",
        plain.c_str());

    const std::string later = transit::departuresUrl(transitous, "x_1", NAN, NAN, Filters(), 6,
                                                     epoch("2026-12-25T22:10:00Z"), 30);
    TEST_ASSERT_TRUE_MESSAGE(contains(later, "&time=2026-12-25T22%3A10%3A00Z"), later.c_str());

    // The date arithmetic behind `time`, across a leap day and a year end.
    TEST_ASSERT_TRUE(contains(transit::departuresUrl(transitous, "x_1", NAN, NAN, Filters(), 6,
                                                     epoch("2028-02-29T23:59:59Z"), 30),
                              "&time=2028-02-29T23%3A59%3A59Z"));
    TEST_ASSERT_TRUE(contains(transit::departuresUrl(transitous, "x_1", NAN, NAN, Filters(), 6,
                                                     epoch("2027-01-01T00:00:00Z"), 30),
                              "&time=2027-01-01T00%3A00%3A00Z"));
}

static void test_motis_mode_filter() {
    const Provider& transitous = provider("api.transitous.org");

    // Everything on: no filter at all, so modes without a product still show.
    TEST_ASSERT_FALSE(contains(transit::departuresUrl(transitous, "x_1", NAN, NAN, Filters(), 6, 0, 30), "mode="));

    Filters noRegional;
    noRegional.regional = false;
    const std::string url = transit::departuresUrl(transitous, "x_1", NAN, NAN, noRegional, 6, 0, 30);
    TEST_ASSERT_TRUE_MESSAGE(
        contains(url, "&mode=SUBURBAN,SUBWAY,TRAM,FUNICULAR,BUS,COACH,FERRY,AERIAL_LIFT,"
                      "HIGHSPEED_RAIL,LONG_DISTANCE,NIGHT_RAIL"),
        url.c_str());
    TEST_ASSERT_FALSE(contains(url, "REGIONAL"));

    Filters onlyBus;
    onlyBus.suburban = onlyBus.subway = onlyBus.tram = onlyBus.ferry = false;
    onlyBus.express = onlyBus.regional = false;
    const std::string bus = transit::departuresUrl(transitous, "x_1", NAN, NAN, onlyBus, 6, 0, 30);
    TEST_ASSERT_TRUE_MESSAGE(bus.size() > 14 && bus.compare(bus.size() - 15, 15, "&mode=BUS,COACH") == 0, bus.c_str());

    // Deprecated modes are understood in answers but never asked for.
    Filters everythingButBus;
    everythingButBus.bus = false;
    const std::string rest = transit::departuresUrl(transitous, "x_1", NAN, NAN, everythingButBus, 6, 0, 30);
    TEST_ASSERT_FALSE(contains(rest, "METRO"));
    TEST_ASSERT_FALSE(contains(rest, "CABLE_CAR"));
    TEST_ASSERT_FALSE(contains(rest, "AREAL_LIFT"));
    TEST_ASSERT_FALSE(contains(rest, "REGIONAL_FAST_RAIL"));
    TEST_ASSERT_FALSE(contains(rest, "=RAIL"));
    TEST_ASSERT_FALSE(contains(rest, ",RAIL"));
}

static void test_nothing_switched_on_means_no_request() {
    Filters none;
    none.suburban = none.subway = none.tram = none.bus = none.ferry = none.express = none.regional = false;
    TEST_ASSERT_FALSE(none.any());
    TEST_ASSERT_EQUAL_STRING("", transit::departuresUrl(provider("api.transitous.org"), "x_1", NAN, NAN,
                                                        none, 6, 0, 30).c_str());
    TEST_ASSERT_EQUAL_STRING("", transit::departuresUrl(provider("v6.bvg.transport.rest"), "900100003", NAN, NAN,
                                                        none, 6, 0, 30).c_str());
}

static void test_motis_lookup_by_position() {
    const Provider& transitous = provider("api.transitous.org");
    const std::string url = transit::departuresUrl(transitous, "gone_1", 52.52148f, 13.41096f, Filters(), 6, 0, 30,
                                                   StopLookup::ByPosition);
    TEST_ASSERT_TRUE_MESSAGE(contains(url, "/api/v6/stoptimes?center=52.5214"), url.c_str());
    TEST_ASSERT_TRUE_MESSAGE(contains(url, ",13.4109"), url.c_str());
    TEST_ASSERT_TRUE_MESSAGE(contains(url, "&radius=100&"), url.c_str());
    // The dead ID must not be sent along: an unknown feed tag fails the whole request.
    TEST_ASSERT_FALSE(contains(url, "stopId"));
    TEST_ASSERT_FALSE(contains(url, "gone_1"));

    TEST_ASSERT_EQUAL_STRING("", transit::departuresUrl(transitous, "gone_1", NAN, NAN, Filters(), 6, 0, 30,
                                                        StopLookup::ByPosition).c_str());
}

// ===== Departures =====

static void test_motis_departures_are_read() {
    Departure list[16];
    const size_t count = parseDepartures(Dialect::Motis, MOTIS_STOPTIMES_ALEXANDERPLATZ, list, 16);
    TEST_ASSERT_EQUAL_UINT(9, count);

    TEST_ASSERT_EQUAL_STRING("RE1", list[0].line);
    TEST_ASSERT_EQUAL_STRING("S Charlottenburg Bhf (Berlin)", list[0].direction);
    TEST_ASSERT_EQUAL_STRING("regional", list[0].product);
    TEST_ASSERT_EQUAL_INT64(epoch("2026-12-25T22:02:00Z"), list[0].when);
    TEST_ASSERT_EQUAL_INT64(epoch("2026-12-25T22:02:00Z"), list[0].plannedWhen);
    TEST_ASSERT_TRUE(list[0].realTime);
    TEST_ASSERT_FALSE(list[0].cancelled);
    TEST_ASSERT_EQUAL_INT32(0, list[0].delaySeconds);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 52.50421f, list[0].destLat);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 13.30233f, list[0].destLon);

    TEST_ASSERT_EQUAL_STRING("S9", list[2].line);
    TEST_ASSERT_EQUAL_STRING("Flughafen BER", list[2].direction);
    TEST_ASSERT_EQUAL_STRING("suburban", list[2].product);
    TEST_ASSERT_FALSE(list[2].realTime);

    // The label is the route's short name, not "RE7 (3739)".
    TEST_ASSERT_EQUAL_STRING("RE7", list[3].line);
    TEST_ASSERT_TRUE(list[3].cancelled);
    // Cancelled, yet the feed still predicts 22:03 for a 20:08 train. It is
    // placed at its timetable time, where it has long dropped off the board.
    TEST_ASSERT_EQUAL_INT64(epoch("2026-12-25T20:08:00Z"), list[3].when);
    TEST_ASSERT_EQUAL_INT32(0, list[3].delaySeconds);

    // Four minutes late: real-time 22:04 against a 22:00 schedule.
    TEST_ASSERT_EQUAL_STRING("RE2", list[5].line);
    TEST_ASSERT_EQUAL_STRING("L\xC3\xBC" "bben, Bahnhof", list[5].direction);
    TEST_ASSERT_EQUAL_INT64(epoch("2026-12-25T22:04:00Z"), list[5].when);
    TEST_ASSERT_EQUAL_INT32(240, list[5].delaySeconds);

    TEST_ASSERT_EQUAL_STRING("U2", list[7].line);
    TEST_ASSERT_EQUAL_STRING("subway", list[7].product);
    TEST_ASSERT_EQUAL_INT32(0, list[7].delaySeconds);
}

static void test_capacity_is_respected() {
    Departure list[3];
    TEST_ASSERT_EQUAL_UINT(3, parseDepartures(Dialect::Motis, MOTIS_STOPTIMES_ALEXANDERPLATZ, list, 3));
    TEST_ASSERT_EQUAL_STRING("S9", list[2].line);
    TEST_ASSERT_EQUAL_UINT(0, parseDepartures(Dialect::Motis, MOTIS_STOPTIMES_ALEXANDERPLATZ, list, 0));
}

static void test_filter_keeps_only_what_is_drawn() {
    JsonDocument whole;
    TEST_ASSERT_FALSE(deserializeJson(whole, MOTIS_STOPTIMES_ALEXANDERPLATZ));
    std::string entry;
    serializeJson(whole["stopTimes"][0], entry);

    JsonDocument filter, doc;
    transit::departureFilter(Dialect::Motis, filter);
    TEST_ASSERT_FALSE(deserializeJson(doc, entry, DeserializationOption::Filter(filter)));
    TEST_ASSERT_FALSE(doc["routeShortName"].isNull());
    TEST_ASSERT_TRUE(doc["agencyName"].isNull());
    TEST_ASSERT_TRUE(doc["tripFrom"].isNull());
    TEST_ASSERT_TRUE(doc["place"]["name"].isNull());

    std::string kept;
    serializeJson(doc, kept);
    TEST_ASSERT_TRUE(kept.size() * 3 < entry.size());
}

static void test_duplicates_from_overlapping_feeds_collapse() {
    Departure list[16];
    size_t count = parseDepartures(Dialect::Motis, MOTIS_STOPTIMES_ALEXANDERPLATZ, list, 16);
    count = transit::dedupeDepartures(list, count);
    TEST_ASSERT_EQUAL_UINT(8, count);
    // One RE1 to Charlottenburg is left, the order of the rest is unchanged.
    TEST_ASSERT_EQUAL_STRING("RE1", list[0].line);
    TEST_ASSERT_EQUAL_STRING("S Charlottenburg Bhf (Berlin)", list[0].direction);
    TEST_ASSERT_EQUAL_STRING("S9", list[1].line);
    TEST_ASSERT_EQUAL_STRING("RE7", list[2].line);
    // The later RE1 (to Frankfurt) is a different train and stays.
    TEST_ASSERT_EQUAL_STRING("RE1", list[7].line);
    TEST_ASSERT_EQUAL_STRING("Frankfurt (Oder), Bahnhof", list[7].direction);
}

static void test_duplicate_detection_is_conservative() {
    Departure list[16];
    size_t count = parseDepartures(Dialect::Motis, MOTIS_STOPTIMES_HAUPTBAHNHOF, list, 16);
    TEST_ASSERT_EQUAL_UINT(6, count);
    count = transit::dedupeDepartures(list, count);
    // The RE1 pair (same schedule, termini 40 m apart, spelled differently) merges.
    // The two 22:16 RE7 entries do not: they name destinations 50 km apart,
    // and guessing that they are one train could hide a real one.
    TEST_ASSERT_EQUAL_UINT(5, count);
    TEST_ASSERT_EQUAL_STRING("RE1", list[0].line);
    TEST_ASSERT_EQUAL_STRING("RE7", list[1].line);
    TEST_ASSERT_TRUE(list[1].cancelled);
    TEST_ASSERT_EQUAL_STRING("RE5", list[2].line);
    TEST_ASSERT_EQUAL_STRING("RE7", list[3].line);
    TEST_ASSERT_EQUAL_STRING("RE7", list[4].line);

    // Same line, same minute, opposite directions: two trains.
    const char* opposite = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:07:00Z","scheduledDeparture":"2026-12-25T22:07:00Z"},
         "mode":"SUBWAY","routeShortName":"U5","headsign":"Hönow","tripTo":{"lat":52.5385,"lon":13.6332}},
        {"place":{"departure":"2026-12-25T22:07:00Z","scheduledDeparture":"2026-12-25T22:07:00Z"},
         "mode":"SUBWAY","routeShortName":"U5","headsign":"Hauptbahnhof","tripTo":{"lat":52.5252,"lon":13.3700}}
    ]})json";
    count = parseDepartures(Dialect::Motis, opposite, list, 16);
    TEST_ASSERT_EQUAL_UINT(2, transit::dedupeDepartures(list, count));

    // The same on a short line, where both ends are close to each other.
    // Bern, bus 11 at Bierhübeli, recorded 2026-12-26: both directions leave
    // at 07:34, their termini are 1.7 km apart.
    const char* shortLine = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-28T07:34:00Z","scheduledDeparture":"2026-12-28T07:34:00Z"},
         "mode":"BUS","routeShortName":"11","tripShortName":"5522","headsign":"Bern, Bahnhof",
         "tripTo":{"lat":46.948605,"lon":7.440440}},
        {"place":{"departure":"2026-12-28T07:34:00Z","scheduledDeparture":"2026-12-28T07:34:00Z"},
         "mode":"BUS","routeShortName":"11","tripShortName":"5244","headsign":"Bern, Neufeld P+R",
         "tripTo":{"lat":46.963050,"lon":7.432202}}
    ]})json";
    count = parseDepartures(Dialect::Motis, shortLine, list, 16);
    TEST_ASSERT_EQUAL_UINT(2, transit::dedupeDepartures(list, count));

    // Still one train: the same line to the same place, spelled differently,
    // the terminus a few metres apart in the two feeds.
    const char* twoFeeds = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-28T07:34:00Z","scheduledDeparture":"2026-12-28T07:34:00Z"},
         "mode":"BUS","routeShortName":"11","headsign":"Bern, Bahnhof","tripTo":{"lat":46.948605,"lon":7.440440}},
        {"place":{"departure":"2026-12-28T07:34:00Z","scheduledDeparture":"2026-12-28T07:34:00Z"},
         "mode":"BUS","routeShortName":"11","headsign":"Bern Bahnhof","tripTo":{"lat":46.948900,"lon":7.440100}}
    ]})json";
    count = parseDepartures(Dialect::Motis, twoFeeds, list, 16);
    TEST_ASSERT_EQUAL_UINT(1, transit::dedupeDepartures(list, count));
}

// The same digits are not always the same train.
static void test_train_numbers_are_compared_with_care() {
    Departure list[4];

    // London Bridge, recorded 2026-12-26: two operators number their trains
    // alike. (Moved to the same minute here; headsigns and termini differ.)
    const char* operators = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-29T08:05:00Z","scheduledDeparture":"2026-12-29T08:05:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"","displayName":"TL322100","tripShortName":"TL322100",
         "headsign":"Brighton","tripTo":{"lat":50.8290,"lon":-0.1410}},
        {"place":{"departure":"2026-12-29T08:05:00Z","scheduledDeparture":"2026-12-29T08:05:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"","displayName":"SE322100","tripShortName":"SE322100",
         "headsign":"Dartford","tripTo":{"lat":51.4474,"lon":0.2190}}
    ]})json";
    size_t count = parseDepartures(Dialect::Motis, operators, list, 4);
    TEST_ASSERT_EQUAL_UINT(2, transit::dedupeDepartures(list, count));

    // Wien Hbf, recorded 2026-12-26: the Austrian and the Hungarian feed
    // carry the same train under different category names, to the same
    // destination; one of them ends the run at the border (152 km short).
    const char* categories = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-29T06:40:00Z","scheduledDeparture":"2026-12-29T06:40:00Z"},
         "mode":"HIGHSPEED_RAIL","routeShortName":"RJX 267","tripShortName":"RJX 267",
         "headsign":"Budapest-Keleti","realTime":true,"tripTo":{"lat":47.5003,"lon":19.0840}},
        {"place":{"departure":"2026-12-29T06:40:00Z","scheduledDeparture":"2026-12-29T06:40:00Z"},
         "mode":"LONG_DISTANCE","routeShortName":"","displayName":"xpress 267","tripShortName":"xpress 267",
         "headsign":"Budapest-Keleti","realTime":false,"tripTo":{"lat":47.8640,"lon":17.2710}}
    ]})json";
    count = parseDepartures(Dialect::Motis, categories, list, 4);
    TEST_ASSERT_EQUAL_UINT(1, transit::dedupeDepartures(list, count));
    TEST_ASSERT_EQUAL_STRING("RJX 267", list[0].line);

    // A bus's number is its operator's own: two lines, two buses.
    const char* buses = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-28T07:34:00Z","scheduledDeparture":"2026-12-28T07:34:00Z"},
         "mode":"BUS","routeShortName":"101","tripShortName":"1173","headsign":"Hinterkappelen"},
        {"place":{"departure":"2026-12-28T07:34:00Z","scheduledDeparture":"2026-12-28T07:34:00Z"},
         "mode":"TRAM","routeShortName":"9","tripShortName":"1173","headsign":"Wabern"}
    ]})json";
    count = parseDepartures(Dialect::Motis, buses, list, 4);
    TEST_ASSERT_EQUAL_UINT(2, transit::dedupeDepartures(list, count));

    // The same bus from two feeds, the destination spelled differently.
    const char* sameBus = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-28T07:34:00Z","scheduledDeparture":"2026-12-28T07:34:00Z"},
         "mode":"BUS","routeShortName":"101","tripShortName":"1173","headsign":"Hinterkappelen, Post"},
        {"place":{"departure":"2026-12-28T07:34:00Z","scheduledDeparture":"2026-12-28T07:34:00Z"},
         "mode":"BUS","routeShortName":"101","tripShortName":"1173","headsign":"Hinterkappelen"}
    ]})json";
    count = parseDepartures(Dialect::Motis, sameBus, list, 4);
    TEST_ASSERT_EQUAL_UINT(1, transit::dedupeDepartures(list, count));

    // One feed writes the category, the other only the number: one train.
    const char* withAndWithout = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:07:00Z","scheduledDeparture":"2026-12-25T22:07:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"RE1","tripShortName":"RE 73824","headsign":"Frankfurt (Oder)"},
        {"place":{"departure":"2026-12-25T22:07:00Z","scheduledDeparture":"2026-12-25T22:07:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"RE1","tripShortName":"073824","headsign":"Frankfurt(Oder)"}
    ]})json";
    count = parseDepartures(Dialect::Motis, withAndWithout, list, 4);
    TEST_ASSERT_EQUAL_UINT(1, transit::dedupeDepartures(list, count));
}

static void test_duplicates_are_recognised_by_train_number() {
    // Prague, recorded 2026-12-25: every train is listed by the national feed
    // and by the city's. The city's feed ends the run where its zone ends
    // (40 km short), abbreviates the destination, and files one train under
    // a different line altogether. The train number is what they share.
    const char* json = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:42:00Z","scheduledDeparture":"2026-12-25T22:42:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"R20","tripShortName":"R 670","displayName":"R20 (R 670)",
         "headsign":"Děčín hlavní nádraží","realTime":false,"tripTo":{"lat":50.7735,"lon":14.2011}},
        {"place":{"departure":"2026-12-25T22:44:00Z","scheduledDeparture":"2026-12-25T22:42:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"R20","tripShortName":"R 670","displayName":"R20",
         "headsign":"Děčín hl.n.","realTime":true,"tripTo":{"lat":50.4266,"lon":14.2641}},
        {"place":{"departure":"2026-12-25T23:01:00Z","scheduledDeparture":"2026-12-25T23:01:00Z"},
         "mode":"LONG_DISTANCE","routeShortName":"Ex3","tripShortName":"rj 579",
         "headsign":"Brno hlavní nádraží","realTime":false,"tripTo":{"lat":49.19,"lon":16.611}},
        {"place":{"departure":"2026-12-25T23:01:00Z","scheduledDeparture":"2026-12-25T23:01:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"R19","tripShortName":"rj 579",
         "headsign":"Brno hl.n.","realTime":false,"tripTo":{"lat":50.0252,"lon":15.2146}},
        {"place":{"departure":"2026-12-25T23:01:00Z","scheduledDeparture":"2026-12-25T23:01:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"S9","tripShortName":"Os 9171",
         "headsign":"Říčany","realTime":false,"tripTo":{"lat":49.9977,"lon":14.6633}}
    ]})json";
    Departure list[8];
    size_t count = parseDepartures(Dialect::Motis, json, list, 8);
    TEST_ASSERT_EQUAL_UINT(5, count);
    TEST_ASSERT_EQUAL_UINT32(670, list[0].runNumber);
    TEST_ASSERT_EQUAL_UINT32(579, list[2].runNumber);
    TEST_ASSERT_EQUAL_UINT32(9171, list[4].runNumber);

    count = transit::dedupeDepartures(list, count);
    TEST_ASSERT_EQUAL_UINT(3, count);
    // The copy with real-time data is the one that stays, in the first one's place.
    TEST_ASSERT_EQUAL_STRING("R20", list[0].line);
    TEST_ASSERT_TRUE(list[0].realTime);
    TEST_ASSERT_EQUAL_INT32(120, list[0].delaySeconds);
    TEST_ASSERT_EQUAL_STRING("Ex3", list[1].line);
    TEST_ASSERT_EQUAL_STRING("S9", list[2].line);

    // A short number is a bus feed's course number, not an identity: two
    // buses of one line leaving in opposite directions in the same minute.
    const char* buses = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:07:00Z","scheduledDeparture":"2026-12-25T22:07:00Z"},
         "mode":"BUS","routeShortName":"42","tripShortName":"12","headsign":"Schlossplatz"},
        {"place":{"departure":"2026-12-25T22:07:00Z","scheduledDeparture":"2026-12-25T22:07:00Z"},
         "mode":"BUS","routeShortName":"42","tripShortName":"12","headsign":"Erwin-Schoettle-Platz"}
    ]})json";
    count = parseDepartures(Dialect::Motis, buses, list, 8);
    TEST_ASSERT_EQUAL_UINT(2, transit::dedupeDepartures(list, count));

    // The same number at another time is tomorrow's train, or the next one.
    const char* later = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:42:00Z","scheduledDeparture":"2026-12-25T22:42:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"R20","tripShortName":"R 670","headsign":"Děčín"},
        {"place":{"departure":"2026-12-25T23:42:00Z","scheduledDeparture":"2026-12-25T23:42:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"R20","tripShortName":"R 670","headsign":"Děčín"}
    ]})json";
    count = parseDepartures(Dialect::Motis, later, list, 8);
    TEST_ASSERT_EQUAL_UINT(2, transit::dedupeDepartures(list, count));

    // Leading zeros and letters are how feeds differ in writing one number.
    const char* spelled = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:02:00Z","scheduledDeparture":"2026-12-25T22:02:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"RE1","tripShortName":"073824","headsign":"A"},
        {"place":{"departure":"2026-12-25T22:02:00Z","scheduledDeparture":"2026-12-25T22:02:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"RE 1","tripShortName":"RE 73824","headsign":"B"},
        {"place":{"departure":"2026-12-25T22:02:00Z","scheduledDeparture":"2026-12-25T22:02:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"RE1","tripShortName":"99999999999999","headsign":"C"},
        {"place":{"departure":"2026-12-25T22:02:00Z","scheduledDeparture":"2026-12-25T22:02:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"RE1","tripShortName":"99999999999999","headsign":"D"}
    ]})json";
    count = parseDepartures(Dialect::Motis, spelled, list, 8);
    TEST_ASSERT_EQUAL_UINT32(73824, list[0].runNumber);
    TEST_ASSERT_EQUAL_UINT32(73824, list[1].runNumber);
    TEST_ASSERT_EQUAL_UINT32(0, list[2].runNumber);  // too long to be one: not used
    TEST_ASSERT_EQUAL_UINT(3, transit::dedupeDepartures(list, count));
}

static void test_duplicate_keeps_the_real_time_copy() {
    const char* json = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:09:00Z","scheduledDeparture":"2026-12-25T22:09:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"RE 1","headsign":"Berlin-Charlottenburg","realTime":false,
         "tripTo":{"lat":52.504173,"lon":13.301819}},
        {"place":{"departure":"2026-12-25T22:14:00Z","scheduledDeparture":"2026-12-25T22:09:00Z"},
         "mode":"REGIONAL_RAIL","routeShortName":"RE1","headsign":"S Charlottenburg Bhf (Berlin)","realTime":true,
         "tripTo":{"lat":52.50421,"lon":13.30233}}
    ]})json";
    Departure list[4];
    size_t count = parseDepartures(Dialect::Motis, json, list, 4);
    TEST_ASSERT_EQUAL_UINT(2, count);
    count = transit::dedupeDepartures(list, count);
    TEST_ASSERT_EQUAL_UINT(1, count);
    TEST_ASSERT_TRUE(list[0].realTime);
    TEST_ASSERT_EQUAL_INT32(300, list[0].delaySeconds);
    TEST_ASSERT_EQUAL_INT64(epoch("2026-12-25T22:14:00Z"), list[0].when);
}

static void test_hafas_departures_are_read() {
    Departure list[16];
    const size_t count = parseDepartures(Dialect::HafasRest, HAFAS_DEPARTURES_ALEXANDERPLATZ, list, 16);
    // Asked for three; transport.rest also returns everything in the last minute.
    TEST_ASSERT_EQUAL_UINT(7, count);

    TEST_ASSERT_EQUAL_STRING("U2", list[0].line);
    TEST_ASSERT_EQUAL_STRING("Pankow", list[0].direction);
    TEST_ASSERT_EQUAL_STRING("subway", list[0].product);
    // 22:58 local time in winter is 21:58 UTC — the offset in the string counts.
    TEST_ASSERT_EQUAL_INT64(epoch("2026-12-25T21:58:00Z"), list[0].when);
    TEST_ASSERT_EQUAL_INT64(epoch("2026-12-25T21:59:00Z"), list[0].plannedWhen);
    TEST_ASSERT_EQUAL_INT32(-60, list[0].delaySeconds);
    TEST_ASSERT_TRUE(list[0].realTime);
    TEST_ASSERT_FALSE(list[0].cancelled);

    TEST_ASSERT_EQUAL_STRING("M5", list[1].line);
    TEST_ASSERT_EQUAL_STRING("tram", list[1].product);
    TEST_ASSERT_EQUAL_INT32(180, list[1].delaySeconds);
    TEST_ASSERT_EQUAL_STRING("200", list[4].line);
    TEST_ASSERT_EQUAL_STRING("bus", list[4].product);
    TEST_ASSERT_EQUAL_STRING("RE2", list[6].line);
    TEST_ASSERT_EQUAL_STRING("regional", list[6].product);

    // Nothing is known about where a HAFAS departure ends, and it is not needed.
    TEST_ASSERT_TRUE(isnan(list[0].destLat));
    TEST_ASSERT_EQUAL_UINT(7, transit::dedupeDepartures(list, count));
}

static void test_cancelled_hafas_departure_uses_the_timetable() {
    const char* json = R"json({"departures":[
        {"when":null,"plannedWhen":"2026-07-06T13:09:00+02:00","delay":null,"cancelled":true,
         "direction":"Warschauer Str.","line":{"name":"M10","product":"tram"}}
    ]})json";
    Departure list[2];
    TEST_ASSERT_EQUAL_UINT(1, parseDepartures(Dialect::HafasRest, json, list, 2));
    TEST_ASSERT_TRUE(list[0].cancelled);
    TEST_ASSERT_FALSE(list[0].realTime);
    // Summer time: +02:00, not the +01:00 the old arithmetic assumed.
    TEST_ASSERT_EQUAL_INT64(epoch("2026-07-06T11:09:00Z"), list[0].when);
}

static void test_entries_without_a_time_are_skipped() {
    const char* motis = R"json({"stopTimes":[
        {"place":{},"mode":"BUS","routeShortName":"100","headsign":"Zoo"},
        {"place":{"departure":"not a time"},"mode":"BUS","routeShortName":"200","headsign":"Zoo"},
        {"place":{"scheduledDeparture":"2026-12-25T22:09:00Z"},"mode":"BUS","routeShortName":"300","headsign":"Zoo"}
    ]})json";
    Departure list[4];
    TEST_ASSERT_EQUAL_UINT(1, parseDepartures(Dialect::Motis, motis, list, 4));
    TEST_ASSERT_EQUAL_STRING("300", list[0].line);
    TEST_ASSERT_EQUAL_INT64(epoch("2026-12-25T22:09:00Z"), list[0].when);

    const char* hafas = R"json({"departures":[
        {"when":null,"plannedWhen":null,"direction":"Zoo","line":{"name":"100","product":"bus"}},
        {"when":"2026-12-25T23:09:00+01:00","direction":"Zoo","line":{"name":"200","product":"bus"}}
    ]})json";
    TEST_ASSERT_EQUAL_UINT(1, parseDepartures(Dialect::HafasRest, hafas, list, 4));
    TEST_ASSERT_EQUAL_STRING("200", list[0].line);
}

static transit::ReadResult readAll(Dialect dialect, const char* json, int* count = nullptr) {
    TextReader reader{json};
    int seen = 0;
    const transit::ReadResult result = transit::readDepartures(dialect, reader, [&](const Departure&) {
        seen++;
        return true;
    });
    if (count) *count = seen;
    return result;
}

static void test_unexpected_shapes_are_errors() {
    using transit::ReadResult;
    // None of these says "nothing leaves here": the board keeps what it has.
    const char* const motis[] = {
        "", "{}", R"({"error":"unknown feed id"})", R"({"stopTimes":"nope"})", R"({"stopTimes":null})",
        R"({"stopTimes":[1,"x",null,[]]})",
        // In the other service's vocabulary.
        HAFAS_DEPARTURES_ALEXANDERPLATZ,
        // Cut off (chunk framing, dropped connection), wherever it happens.
        R"({"stopTimes")", R"({"stopTimes":[)", R"({"stopTimes":[{"place":{"depart)", R"({"stopTimes":[{})",
        R"({"stopTimes":[{},)", R"({"stopTimes":[{} {}]})",
    };
    for (const char* json : motis) {
        int count = -1;
        TEST_ASSERT_TRUE_MESSAGE(readAll(Dialect::Motis, json, &count) == ReadResult::Malformed, json);
        TEST_ASSERT_EQUAL_INT(0, count);
    }
    TEST_ASSERT_TRUE(readAll(Dialect::HafasRest, "[]") == ReadResult::Malformed);
    TEST_ASSERT_TRUE(readAll(Dialect::HafasRest, MOTIS_STOPTIMES_ALEXANDERPLATZ) == ReadResult::Malformed);

    // These do.
    TEST_ASSERT_TRUE(readAll(Dialect::HafasRest, R"({"departures":[]})") == ReadResult::Complete);
    TEST_ASSERT_TRUE(readAll(Dialect::HafasRest, "{ \"departures\" : [ \n ] }") == ReadResult::Complete);
}

static void test_reading_stops_when_the_visitor_has_enough() {
    TextReader reader{MOTIS_STOPTIMES_ALEXANDERPLATZ};
    int seen = 0;
    const transit::ReadResult result = transit::readDepartures(Dialect::Motis, reader, [&](const Departure&) {
        return ++seen < 2;
    });
    TEST_ASSERT_TRUE(result == transit::ReadResult::Stopped);
    TEST_ASSERT_EQUAL_INT(2, seen);
    TEST_ASSERT_TRUE(reader.taken < strlen(MOTIS_STOPTIMES_ALEXANDERPLATZ) / 2);
}

static Departure leaving(const char* line, const char* product, const char* direction) {
    Departure d{};
    snprintf(d.line, sizeof(d.line), "%s", line);
    snprintf(d.product, sizeof(d.product), "%s", product);
    snprintf(d.direction, sizeof(d.direction), "%s", direction);
    return d;
}

static void test_station_filter_picks_lines_and_drops_destinations() {
    transit::StationFilter filter;
    TEST_ASSERT_TRUE(filter.empty());
    TEST_ASSERT_TRUE(filter.shows(leaving("U2", "subway", "Pankow")));

    filter.lines = "U2\tsubway\n1\ttram\nM4";
    filter.hidden = "U2\tRuhleben\nM4\tFalkenberg";
    TEST_ASSERT_FALSE(filter.empty());
    TEST_ASSERT_TRUE(filter.shows(leaving("U2", "subway", "Pankow")));
    TEST_ASSERT_FALSE(filter.shows(leaving("U2", "subway", "Ruhleben")));
    // A short working has a destination nobody could rule out or allow.
    TEST_ASSERT_TRUE(filter.shows(leaving("U2", "subway", "Olympia-Stadion")));
    TEST_ASSERT_FALSE(filter.shows(leaving("U21", "subway", "Pankow")));
    TEST_ASSERT_FALSE(filter.shows(leaving("U", "subway", "Pankow")));
    TEST_ASSERT_TRUE(filter.shows(leaving("1", "tram", "Bensberg")));
    TEST_ASSERT_FALSE(filter.shows(leaving("1", "bus", "Bensberg")));
    TEST_ASSERT_TRUE(filter.shows(leaving("1", "", "Bensberg")));
    TEST_ASSERT_TRUE(filter.shows(leaving("M4", "tram", "Hackescher Markt")));
    TEST_ASSERT_FALSE(filter.shows(leaving("M4", "tram", "Falkenberg")));

    // Destinations can be ruled out without choosing lines.
    filter.lines = "";
    TEST_ASSERT_TRUE(filter.shows(leaving("S7", "suburban", "Ahrensfelde")));
    TEST_ASSERT_FALSE(filter.shows(leaving("U2", "subway", "Ruhleben")));

    // A tram 1 and a bus 1 may both go to the same place.
    filter.hidden = "1\tHauptbahnhof\ttram";
    TEST_ASSERT_FALSE(filter.shows(leaving("1", "tram", "Hauptbahnhof")));
    TEST_ASSERT_TRUE(filter.shows(leaving("1", "bus", "Hauptbahnhof")));
    TEST_ASSERT_TRUE(filter.shows(leaving("1", "tram", "Bensberg")));
}

static void test_long_distance_trains_are_chosen_by_kind() {
    // As the BVG service sends them: every train has a number of its own.
    const char* json = R"json({"departures":[
        {"when":"2026-12-27T18:00:00+01:00","direction":"München Hbf","line":{"name":"ICE 1605","product":"express"}},
        {"when":"2026-12-27T18:10:00+01:00","direction":"Hamburg-Altona","line":{"name":"ICE 706","product":"express"}},
        {"when":"2026-12-27T18:20:00+01:00","direction":"Köln Hbf","line":{"name":"1242","product":"express"}},
        {"when":"2026-12-27T18:30:00+01:00","direction":"Köln Hbf","line":{"name":"1325","product":"express"}},
        {"when":"2026-12-27T18:40:00+01:00","direction":"Zoo","line":{"name":"100","product":"bus"}}
    ]})json";
    Departure list[5];
    TEST_ASSERT_EQUAL_UINT(5, parseDepartures(Dialect::HafasRest, json, list, 5));
    TEST_ASSERT_EQUAL_STRING("ICE 1605", list[0].line);  // the badge keeps the number

    transit::LineCollector collector;
    for (const Departure& d : list) collector.add(d);
    JsonDocument doc;
    collector.write(doc);
    TEST_ASSERT_EQUAL_UINT(3, doc.as<JsonArray>().size());
    TEST_ASSERT_EQUAL_STRING("ICE", doc[0]["line"]);
    TEST_ASSERT_EQUAL_UINT(2, doc[0]["directions"].size());
    TEST_ASSERT_EQUAL_STRING("Weitere Fernzüge", doc[1]["line"]);
    TEST_ASSERT_EQUAL_STRING("100", doc[2]["line"]);

    // What was picked today fits the trains of tomorrow.
    transit::StationFilter filter;
    filter.lines = "ICE\texpress";
    filter.hidden = "ICE\tHamburg-Altona\texpress";
    TEST_ASSERT_TRUE(filter.shows(list[0]));
    TEST_ASSERT_FALSE(filter.shows(list[1]));
    TEST_ASSERT_FALSE(filter.shows(list[2]));
    TEST_ASSERT_TRUE(filter.shows(leaving("ICE 9999", "express", "Basel SBB")));
    filter.lines = "Weitere Fernzüge\texpress";
    TEST_ASSERT_TRUE(filter.shows(list[3]));
    TEST_ASSERT_FALSE(filter.shows(list[4]));

    // Transitous names lines, also with a bare number: those stay apart.
    transit::LineCollector lines;
    lines.add(leaving("10", "express", "Köln Hbf"));
    lines.add(leaving("FLX10", "express", "Köln Hbf"));
    lines.add(leaving("FlixTrain FLX20", "express", "Köln Hbf"));
    lines.add(leaving("RE 1", "regional", "Magdeburg"));
    lines.write(doc);
    TEST_ASSERT_EQUAL_STRING("10", doc[0]["line"]);
    TEST_ASSERT_EQUAL_STRING("FLX10", doc[1]["line"]);
    TEST_ASSERT_EQUAL_STRING("FlixTrain FLX20", doc[2]["line"]);
    TEST_ASSERT_EQUAL_STRING("RE 1", doc[3]["line"]);
}

static void test_station_filter_narrows_the_request() {
    transit::StationFilter filter;
    Filters base;
    base.bus = false;
    TEST_ASSERT_TRUE(filter.narrow(base) == base);

    filter.lines = "U2\tsubway\nM4\ttram\n100\tbus";
    const Filters wanted = filter.narrow(base);
    TEST_ASSERT_TRUE(wanted.subway && wanted.tram);
    TEST_ASSERT_FALSE(wanted.bus);  // switched off for the whole device
    TEST_ASSERT_FALSE(wanted.suburban || wanted.ferry || wanted.express || wanted.regional);

    // A line that does not say what it is: ask for everything.
    filter.lines = "U2\tsubway\nX1";
    TEST_ASSERT_TRUE(filter.narrow(base) == base);
    filter.lines = "U2\tsubway\nX1\thovercraft";
    TEST_ASSERT_TRUE(filter.narrow(base) == base);
}

static void test_station_filter_shape_is_checked() {
    TEST_ASSERT_TRUE(transit::isValidStationFilter("", ""));
    TEST_ASSERT_TRUE(transit::isValidStationFilter("U2\tsubway\nM4\ttram", "U2\tS+U Pankow"));
    TEST_ASSERT_TRUE(transit::isValidStationFilter("", ("U2\t" + std::string(71, 'x') + "\tsubway").c_str()));
    TEST_ASSERT_FALSE(transit::isValidStationFilter("", "U2\tPankow\tno such product"));
    TEST_ASSERT_FALSE(transit::isValidStationFilter("U2\r\n", ""));
    // A choice without a line in it would leave the station empty for good.
    TEST_ASSERT_FALSE(transit::isValidStationFilter("\n", ""));
    TEST_ASSERT_FALSE(transit::isValidStationFilter("\tsubway", ""));
    TEST_ASSERT_FALSE(transit::isValidStationFilter("a line name of 24 letters", ""));
    TEST_ASSERT_FALSE(transit::isValidStationFilter("", ("U2\t" + std::string(72, 'x')).c_str()));
    TEST_ASSERT_TRUE(transit::isValidStationFilter("", ("U2\t" + std::string(71, 'x')).c_str()));
    std::string rows;
    while (rows.size() <= transit::FILTER_LINES_MAX) rows += "U2\tsubway\n";
    TEST_ASSERT_FALSE(transit::isValidStationFilter(rows.c_str(), ""));
    TEST_ASSERT_FALSE(transit::isValidStationFilter(nullptr, ""));
}

static void test_lines_of_a_station_are_collected() {
    transit::LineCollector collector;
    collector.add(leaving("U2", "subway", "Pankow"));
    collector.add(leaving("U2", "subway", "Ruhleben"));
    collector.add(leaving("U2", "subway", "Pankow"));
    collector.add(leaving("1", "bus", ""));
    collector.add(leaving("1", "tram", "Bensberg"));
    collector.add(leaving("", "tram", "Nowhere"));
    JsonDocument doc;
    collector.write(doc);
    std::string json;
    serializeJson(doc, json);
    TEST_ASSERT_EQUAL_STRING(
        R"([{"line":"U2","product":"subway","directions":["Pankow","Ruhleben"]},)"
        R"({"line":"1","product":"bus","directions":[]},)"
        R"({"line":"1","product":"tram","directions":["Bensberg"]}])",
        json.c_str());
}

static void test_labels_are_cut_on_character_boundaries() {
    const char* json = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"BUS",
         "routeShortName":"","displayName":"Schnellbus Ü1","headsign":"  Köln Hbf  "},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"TRAM",
         "routeShortName":"ÄÖÜäöüßÄÖÜ","headsign":""},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"OTHER",
         "routeShortName":"","displayName":"","tripShortName":"","routeLongName":"Seilbahn",
         "headsign":"","tripTo":{"name":"Bergstation"}}
    ]})json";
    Departure list[4];
    TEST_ASSERT_EQUAL_UINT(3, parseDepartures(Dialect::Motis, json, list, 4));

    // Nine glyphs of a single long word, taken from displayName because
    // there is no short name.
    TEST_ASSERT_EQUAL_STRING("Schnellbu", list[0].line);
    TEST_ASSERT_EQUAL_STRING("K\xC3\xB6ln Hbf", list[0].direction);

    // Nine two-byte characters fit; the cut falls between characters.
    TEST_ASSERT_EQUAL_STRING("\xC3\x84\xC3\x96\xC3\x9C\xC3\xA4\xC3\xB6\xC3\xBC\xC3\x9F\xC3\x84\xC3\x96", list[1].line);
    TEST_ASSERT_EQUAL_STRING("", list[1].direction);

    // No category for this mode, and the direction falls back to the trip's end.
    TEST_ASSERT_EQUAL_STRING("Seilbahn", list[2].line);
    TEST_ASSERT_EQUAL_STRING("", list[2].product);
    TEST_ASSERT_EQUAL_STRING("Bergstation", list[2].direction);
}

// A label that is cut must not turn into another train's.
static void test_labels_never_lose_part_of_a_number() {
    const char* motis = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"HIGHSPEED_RAIL","routeShortName":"ICE 1005"},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"HIGHSPEED_RAIL","routeShortName":"ICE 10056"},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"HIGHSPEED_RAIL","routeShortName":"ICE 100567"},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"NIGHT_RAIL","routeShortName":"EuroNight 123"},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"REGIONAL_RAIL","routeShortName":"",
         "displayName":"SE322200"},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"BUS","routeShortName":"Linie  100  Nord"},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"HIGHSPEED_RAIL","routeShortName":"ICE 1005 Berlin"},
        {"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"BUS","routeShortName":"Bus M 41 E"}
    ]})json";
    Departure list[12];
    TEST_ASSERT_EQUAL_UINT(8, parseDepartures(Dialect::Motis, motis, list, 12));
    TEST_ASSERT_EQUAL_STRING("ICE 1005", list[0].line);
    TEST_ASSERT_EQUAL_STRING("ICE 10056", list[1].line);
    // Ten characters: the number goes as a whole rather than as "ICE 10056".
    TEST_ASSERT_EQUAL_STRING("ICE", list[2].line);
    // The cut falls between two words anyway.
    TEST_ASSERT_EQUAL_STRING("EuroNight", list[3].line);
    TEST_ASSERT_EQUAL_STRING("SE322200", list[4].line);
    TEST_ASSERT_EQUAL_STRING("Linie", list[5].line);
    // The ninth character is the space between two words: the words before
    // it are complete and stay.
    TEST_ASSERT_EQUAL_STRING("ICE 1005", list[6].line);
    TEST_ASSERT_EQUAL_STRING("Bus M 41", list[7].line);

    // Nine characters and a byte that is never drawn: nothing was cut.
    const std::string stray =
        std::string(R"({"stopTimes":[{"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"HIGHSPEED_RAIL",)") +
        R"("routeShortName":"ICE 10056)" + "\xFF" + R"("}]})";
    TEST_ASSERT_EQUAL_UINT(1, parseDepartures(Dialect::Motis, stray.c_str(), list, 12));
    TEST_ASSERT_EQUAL_STRING("ICE 10056", list[0].line);

    // transport.rest names long-distance trains with their number.
    const char* hafas = R"json({"departures":[
        {"when":"2026-12-28T08:36:00+01:00","plannedWhen":"2026-12-28T08:36:00+01:00","delay":0,
         "direction":"München Hbf","line":{"name":"ICE 1005","product":"express"}}
    ]})json";
    TEST_ASSERT_EQUAL_UINT(1, parseDepartures(Dialect::HafasRest, hafas, list, 12));
    TEST_ASSERT_EQUAL_STRING("ICE 1005", list[0].line);
}

static void test_overlong_and_malformed_text_stays_valid() {
    // A destination longer than the buffer, ending in a multi-byte character
    // right at the limit, and a string with broken UTF-8 in it.
    std::string longName(transit::DIRECTION_BYTES - 2, 'a');
    longName += "\xC3\xBC\xC3\xBC\xC3\xBC";
    std::string json = R"({"stopTimes":[{"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"BUS",)"
                       R"("routeShortName":"1","headsign":")" + longName + R"("}]})";
    Departure list[2];
    TEST_ASSERT_EQUAL_UINT(1, parseDepartures(Dialect::Motis, json.c_str(), list, 2));
    const size_t length = strlen(list[0].direction);
    TEST_ASSERT_TRUE(length < transit::DIRECTION_BYTES);
    // Either the whole two-byte character made it or none of it did.
    TEST_ASSERT_TRUE((unsigned char)list[0].direction[length - 1] == 'a' ||
                     (unsigned char)list[0].direction[length - 1] == 0xBC);
    if ((unsigned char)list[0].direction[length - 1] == 0xBC) {
        TEST_ASSERT_EQUAL_HEX8(0xC3, (unsigned char)list[0].direction[length - 2]);
    }

    // Broken UTF-8: a lead byte without its continuation, a continuation
    // without its lead, a string that ends in a lead byte, and a byte that is
    // never valid. Each is left out; what remains is valid to draw.
    const char* broken[][2] = {
        {"K\xC3ln", "Kln"}, {"K\xB6ln", "Kln"}, {"Koel\xC3", "Koel"}, {"K\xFFln", "Kln"},
        {"\xE2\x82", ""},  // two thirds of a euro sign
    };
    for (const auto& sample : broken) {
        std::string doc = R"({"stopTimes":[{"place":{"departure":"2026-12-25T22:09:00Z"},"mode":"BUS",)"
                          R"("routeShortName":"1","headsign":")";
        doc += sample[0];
        doc += R"("}]})";
        TEST_ASSERT_EQUAL_UINT(1, parseDepartures(Dialect::Motis, doc.c_str(), list, 2));
        TEST_ASSERT_EQUAL_STRING(sample[1], list[0].direction);
    }
}

static void test_absurd_delays_are_ignored() {
    const char* json = R"json({"stopTimes":[
        {"place":{"departure":"2026-12-25T22:09:00Z","scheduledDeparture":"2026-12-20T22:09:00Z"},
         "mode":"BUS","routeShortName":"100","headsign":"Zoo","realTime":true},
        {"place":{"departure":"2026-12-25T22:09:00Z","scheduledDeparture":"2026-12-25T22:04:00Z"},
         "mode":"BUS","routeShortName":"100","headsign":"Zoo","realTime":false}
    ]})json";
    Departure list[2];
    TEST_ASSERT_EQUAL_UINT(2, parseDepartures(Dialect::Motis, json, list, 2));
    TEST_ASSERT_EQUAL_INT32(0, list[0].delaySeconds);
    // Without real-time data the difference is not a delay either.
    TEST_ASSERT_EQUAL_INT32(0, list[1].delaySeconds);
}

static Departure at(const char* line, int64_t when) {
    Departure d;
    memset(&d, 0, sizeof(d));
    strncpy(d.line, line, sizeof(d.line) - 1);
    d.when = when;
    return d;
}

static void test_merged_board_keeps_the_earliest() {
    Departure list[4];
    size_t count = 0;
    count = transit::insertByTime(list, count, 4, at("B", 200));
    count = transit::insertByTime(list, count, 4, at("A", 100));
    count = transit::insertByTime(list, count, 4, at("D", 400));
    count = transit::insertByTime(list, count, 4, at("C", 300));
    TEST_ASSERT_EQUAL_UINT(4, count);
    TEST_ASSERT_EQUAL_STRING("A", list[0].line);
    TEST_ASSERT_EQUAL_STRING("B", list[1].line);
    TEST_ASSERT_EQUAL_STRING("C", list[2].line);
    TEST_ASSERT_EQUAL_STRING("D", list[3].line);

    // Full: an earlier departure from the next station pushes the latest out...
    count = transit::insertByTime(list, count, 4, at("E", 250));
    TEST_ASSERT_EQUAL_UINT(4, count);
    TEST_ASSERT_EQUAL_STRING("A", list[0].line);
    TEST_ASSERT_EQUAL_STRING("B", list[1].line);
    TEST_ASSERT_EQUAL_STRING("E", list[2].line);
    TEST_ASSERT_EQUAL_STRING("C", list[3].line);

    // ...and one later than everything on a full board is not taken.
    count = transit::insertByTime(list, count, 4, at("F", 900));
    TEST_ASSERT_EQUAL_UINT(4, count);
    TEST_ASSERT_EQUAL_STRING("C", list[3].line);

    // Same minute: first come, first shown.
    count = transit::insertByTime(list, count, 4, at("G", 100));
    TEST_ASSERT_EQUAL_STRING("A", list[0].line);
    TEST_ASSERT_EQUAL_STRING("G", list[1].line);
    TEST_ASSERT_EQUAL_STRING("B", list[2].line);
    TEST_ASSERT_EQUAL_STRING("E", list[3].line);

    count = transit::insertByTime(list, count, 4, at("H", 50));
    TEST_ASSERT_EQUAL_STRING("H", list[0].line);
    TEST_ASSERT_EQUAL_STRING("B", list[3].line);

    TEST_ASSERT_EQUAL_UINT(0, transit::insertByTime(list, 0, 0, at("X", 1)));
    TEST_ASSERT_EQUAL_UINT(1, transit::insertByTime(list, 0, 1, at("X", 5)));
    TEST_ASSERT_EQUAL_UINT(1, transit::insertByTime(list, 1, 1, at("Y", 3)));
    TEST_ASSERT_EQUAL_STRING("Y", list[0].line);
}

// ===== The board between two fetches =====

static Departure from(const char* line, int64_t when, uint8_t station, uint8_t walkMinutes = 0) {
    Departure departure = at(line, when);
    departure.station = station;
    departure.walkMinutes = walkMinutes;
    return departure;
}

static void expect_board(const char* expected, const Departure* pool, size_t count, int64_t now,
                         int perStation) {
    uint8_t picked[16];
    const size_t chosen = transit::selectBoard(pool, count, now, perStation, 60, picked, 16);
    std::string lines;
    for (size_t i = 0; i < chosen; i++) {
        if (i) lines += ' ';
        lines += pool[picked[i]].line;
    }
    TEST_ASSERT_EQUAL_STRING(expected, lines.c_str());
}

static void test_board_moves_on_between_fetches() {
    // Fetched at t=1000 for a board of two rows: five departures, a minute apart.
    Departure pool[8];
    size_t count = 0;
    count = transit::insertByTime(pool, count, 8, from("A", 1060, 0));
    count = transit::insertByTime(pool, count, 8, from("B", 1120, 0));
    count = transit::insertByTime(pool, count, 8, from("C", 1180, 0));
    count = transit::insertByTime(pool, count, 8, from("D", 1240, 0));
    count = transit::insertByTime(pool, count, 8, from("E", 1300, 0));

    expect_board("A B", pool, count, 1000, 2);
    // Just left: still a row for a moment, as it is right after a fetch...
    expect_board("A B", pool, count, 1100, 2);
    expect_board("A B", pool, count, 1120, 2);
    // ...then the next one moves up, without asking the source again.
    expect_board("B C", pool, count, 1121, 2);
    expect_board("D E", pool, count, 1241, 2);
    // The pool runs dry rather than showing what has left.
    expect_board("E", pool, count, 1350, 2);
    expect_board("", pool, count, 1361, 2);
    expect_board("", pool, 0, 1000, 2);
}

static void test_board_keeps_each_stations_share() {
    // A busy stop (0) and a quiet one (1) on one board, two rows each: the
    // busy one must not push the quiet one off.
    Departure pool[8];
    size_t count = 0;
    count = transit::insertByTime(pool, count, 8, from("U2", 1060, 0));
    count = transit::insertByTime(pool, count, 8, from("U5", 1090, 0));
    count = transit::insertByTime(pool, count, 8, from("U8", 1120, 0));
    count = transit::insertByTime(pool, count, 8, from("Bus", 1500, 1));
    count = transit::insertByTime(pool, count, 8, from("U2", 1150, 0));
    count = transit::insertByTime(pool, count, 8, from("Bus", 2400, 1));

    expect_board("U2 U5 Bus Bus", pool, count, 1000, 2);
    // In time order, whichever station a row belongs to.
    expect_board("U8 U2 Bus Bus", pool, count, 1151, 2);
    expect_board("Bus Bus", pool, count, 1300, 2);

    // A station index beyond the table shares the last slot instead of
    // writing past it.
    Departure odd[3] = {from("X", 1100, 200), from("Y", 1200, 250), from("Z", 1300, 7)};
    expect_board("X", odd, 3, 1000, 1);
}

static void test_board_leaves_out_what_cannot_be_reached() {
    // Five minutes' walk to station 0, none to station 1.
    Departure pool[8];
    size_t count = 0;
    count = transit::insertByTime(pool, count, 8, from("near", 1100, 1));
    count = transit::insertByTime(pool, count, 8, from("soon", 1200, 0, 5));
    count = transit::insertByTime(pool, count, 8, from("later", 1500, 0, 5));
    count = transit::insertByTime(pool, count, 8, from("far", 1900, 0, 5));

    // 200 s to go, 300 s to walk: not on the board. 500 s to go: on it.
    expect_board("near later", pool, count, 1000, 1);
    // Exactly the walk away still counts as reachable...
    expect_board("later", pool, count, 1200, 1);
    // ...one second less does not, and the next one takes the row.
    expect_board("far", pool, count, 1201, 1);
}

static void test_board_respects_its_capacity() {
    Departure pool[4] = {from("A", 1100, 0), from("B", 1200, 0), from("C", 1300, 0), from("D", 1400, 0)};
    uint8_t picked[2];
    TEST_ASSERT_EQUAL_UINT(2, transit::selectBoard(pool, 4, 1000, 10, 60, picked, 2));
    TEST_ASSERT_EQUAL_UINT8(0, picked[0]);
    TEST_ASSERT_EQUAL_UINT8(1, picked[1]);
    TEST_ASSERT_EQUAL_UINT(0, transit::selectBoard(pool, 4, 1000, 0, 60, picked, 2));
    TEST_ASSERT_EQUAL_UINT(0, transit::selectBoard(pool, 4, 1000, 10, 60, picked, 0));
}

static void test_modes_map_to_products() {
    TEST_ASSERT_EQUAL_STRING("suburban", transit::productForMode("SUBURBAN"));
    TEST_ASSERT_EQUAL_STRING("subway", transit::productForMode("SUBWAY"));
    TEST_ASSERT_EQUAL_STRING("subway", transit::productForMode("METRO"));
    TEST_ASSERT_EQUAL_STRING("tram", transit::productForMode("TRAM"));
    TEST_ASSERT_EQUAL_STRING("bus", transit::productForMode("COACH"));
    TEST_ASSERT_EQUAL_STRING("ferry", transit::productForMode("FERRY"));
    TEST_ASSERT_EQUAL_STRING("express", transit::productForMode("HIGHSPEED_RAIL"));
    TEST_ASSERT_EQUAL_STRING("express", transit::productForMode("NIGHT_RAIL"));
    TEST_ASSERT_EQUAL_STRING("regional", transit::productForMode("REGIONAL_RAIL"));
    TEST_ASSERT_EQUAL_STRING("regional", transit::productForMode("REGIONAL_FAST_RAIL"));
    TEST_ASSERT_EQUAL_STRING("", transit::productForMode("AIRPLANE"));
    TEST_ASSERT_EQUAL_STRING("", transit::productForMode("SOMETHING_NEW"));
    TEST_ASSERT_EQUAL_STRING("", transit::productForMode(""));
    TEST_ASSERT_EQUAL_STRING("", transit::productForMode(nullptr));
}

// ===== Station search =====

static size_t searchStations(Dialect dialect, const char* json, JsonDocument& out, size_t maxResults,
                             JsonDocument& raw) {
    const DeserializationError err = transit::readStationSearch(dialect, json, raw);
    TEST_ASSERT_FALSE_MESSAGE(err, err.c_str());
    return transit::normalizeStations(dialect, raw, out, maxResults);
}

static void test_motis_station_search() {
    JsonDocument raw, out;
    TEST_ASSERT_EQUAL_UINT(6, searchStations(Dialect::Motis, MOTIS_GEOCODE_HAUPTBAHNHOF, out, 10, raw));

    JsonObjectConst first = out[0];
    TEST_ASSERT_EQUAL_STRING("stop", first["type"] | "");
    TEST_ASSERT_EQUAL_STRING("Hauptbahnhof", first["name"] | "");
    // Nationwide, the bare name is not enough.
    TEST_ASSERT_EQUAL_STRING("Stuttgart", first["detail"] | "");
    TEST_ASSERT_EQUAL_STRING("at-Railway-Current-Reference-Data-2026_de:08111:6115:1:1", first["id"] | "");
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 48.784748f, first["lat"] | 0.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 9.183217f, first["lon"] | 0.0f);

    // A name that already says where it is gets no second mention.
    TEST_ASSERT_EQUAL_STRING("Wien Hauptbahnhof", out[3]["name"] | "");
    TEST_ASSERT_EQUAL_STRING("", out[3]["detail"] | "x");
    TEST_ASSERT_EQUAL_STRING("Ulm, Hauptbahnhof", out[5]["name"] | "");
    TEST_ASSERT_EQUAL_STRING("", out[5]["detail"] | "x");

    JsonDocument raw2, capped;
    TEST_ASSERT_EQUAL_UINT(2, searchStations(Dialect::Motis, MOTIS_GEOCODE_HAUPTBAHNHOF, capped, 2, raw2));
    TEST_ASSERT_EQUAL_UINT(2, capped.as<JsonArrayConst>().size());
}

static void test_hafas_station_search() {
    JsonDocument raw, out;
    TEST_ASSERT_EQUAL_UINT(5, searchStations(Dialect::HafasRest, HAFAS_LOCATIONS_ALEXANDERPLATZ, out, 10, raw));
    JsonObjectConst first = out[0];
    TEST_ASSERT_EQUAL_STRING("stop", first["type"] | "");
    TEST_ASSERT_EQUAL_STRING("900100003", first["id"] | "");
    TEST_ASSERT_EQUAL_STRING("S+U Alexanderplatz Bhf (Berlin)", first["name"] | "");
    TEST_ASSERT_EQUAL_STRING("", first["detail"] | "x");
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 52.521508f, first["lat"] | 0.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 13.411267f, first["lon"] | 0.0f);
}

static void test_station_search_drops_what_cannot_be_saved() {
    const char* motis = R"json([
        {"type":"ADDRESS","id":"x_1","name":"Alexanderplatz 1","lat":52.5,"lon":13.4},
        {"type":"STOP","id":"","name":"No ID","lat":52.5,"lon":13.4},
        {"type":"STOP","id":"900100003","name":"Numeric ID","lat":52.5,"lon":13.4},
        {"type":"STOP","id":"x_2","name":"","lat":52.5,"lon":13.4},
        {"type":"STOP","id":"x_3","name":"No position"},
        {"type":"STOP","id":"x_4","name":"Bad position","lat":123.0,"lon":13.4}
    ])json";
    JsonDocument raw, out;
    TEST_ASSERT_EQUAL_UINT(2, searchStations(Dialect::Motis, motis, out, 10, raw));
    TEST_ASSERT_EQUAL_STRING("x_3", out[0]["id"] | "");
    TEST_ASSERT_TRUE(out[0]["lat"].isNull());
    TEST_ASSERT_EQUAL_STRING("x_4", out[1]["id"] | "");
    TEST_ASSERT_TRUE(out[1]["lat"].isNull());

    const char* hafas = R"json([
        {"type":"location","id":"770001","name":"An address","latitude":52.5,"longitude":13.4},
        {"type":"station","id":"900100003","name":"A station","location":{"latitude":52.5,"longitude":13.4}},
        {"type":"stop","id":"de:11000:900100003","name":"Wrong kind of ID"}
    ])json";
    JsonDocument raw2, out2;
    TEST_ASSERT_EQUAL_UINT(1, searchStations(Dialect::HafasRest, hafas, out2, 10, raw2));
    TEST_ASSERT_EQUAL_STRING("900100003", out2[0]["id"] | "");
    TEST_ASSERT_EQUAL_STRING("stop", out2[0]["type"] | "");

    JsonDocument raw3, out3;
    TEST_ASSERT_EQUAL_UINT(0, searchStations(Dialect::Motis, R"({"error":"nope"})", out3, 10, raw3));
    TEST_ASSERT_EQUAL_UINT(0, out3.as<JsonArrayConst>().size());
}

static void test_counterpart_is_confirmed_by_position() {
    JsonDocument raw, out;
    searchStations(Dialect::Motis, MOTIS_GEOCODE_ALEXANDERPLATZ, out, 10, raw);
    JsonArrayConst hits = out.as<JsonArrayConst>();
    TEST_ASSERT_EQUAL_UINT(4, hits.size());

    // Where BVG puts S+U Alexanderplatz: 20 m from the first hit.
    TEST_ASSERT_EQUAL_INT(0, transit::pickCounterpart(hits, 52.521508f, 13.411267f));
    // A station saved in Chur picks the Chur hit, not the better-ranked Berlin one.
    TEST_ASSERT_EQUAL_INT(2, transit::pickCounterpart(hits, 46.8523f, 9.5314f));
    // Saved in Hamburg: none of these is that station.
    TEST_ASSERT_EQUAL_INT(-1, transit::pickCounterpart(hits, 53.5528f, 10.0067f));
    // No position on record (saved by an older firmware): the first hit.
    TEST_ASSERT_EQUAL_INT(0, transit::pickCounterpart(hits, NAN, NAN));

    JsonDocument empty;
    empty.to<JsonArray>();
    TEST_ASSERT_EQUAL_INT(-1, transit::pickCounterpart(empty.as<JsonArrayConst>(), NAN, NAN));
    TEST_ASSERT_EQUAL_INT(-1, transit::pickCounterpart(empty.as<JsonArrayConst>(), 52.5f, 13.4f));
}

static void test_distance() {
    // S+U Alexanderplatz as BVG and as Transitous place it.
    TEST_ASSERT_FLOAT_WITHIN(5.0f, 21.0f, (float)transit::distanceMeters(52.521508, 13.411267, 52.52148, 13.410961));
    // Alexanderplatz to Zoologischer Garten: 1.6 km south, 5.3 km west.
    TEST_ASSERT_FLOAT_WITHIN(60.0f, 5560.0f, (float)transit::distanceMeters(52.521508, 13.411267, 52.507222, 13.332500));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, (float)transit::distanceMeters(52.5, 13.4, 52.5, 13.4));

    TEST_ASSERT_TRUE(transit::hasPosition(52.5f, 13.4f));
    TEST_ASSERT_TRUE(transit::hasPosition(0.0f, 0.0f));
    TEST_ASSERT_FALSE(transit::hasPosition(NAN, 13.4f));
    TEST_ASSERT_FALSE(transit::hasPosition(52.5f, NAN));
    TEST_ASSERT_FALSE(transit::hasPosition(91.0f, 13.4f));
    TEST_ASSERT_FALSE(transit::hasPosition(52.5f, 181.0f));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_provider_table);
    RUN_TEST(test_unknown_hosts_are_refused);
    RUN_TEST(test_another_motis_server_is_one_table_row);
    RUN_TEST(test_station_ids_belong_to_one_dialect);
    RUN_TEST(test_url_encoding);
    RUN_TEST(test_station_search_urls);
    RUN_TEST(test_hafas_departures_url);
    RUN_TEST(test_motis_departures_url);
    RUN_TEST(test_motis_mode_filter);
    RUN_TEST(test_nothing_switched_on_means_no_request);
    RUN_TEST(test_motis_lookup_by_position);
    RUN_TEST(test_motis_departures_are_read);
    RUN_TEST(test_capacity_is_respected);
    RUN_TEST(test_filter_keeps_only_what_is_drawn);
    RUN_TEST(test_duplicates_from_overlapping_feeds_collapse);
    RUN_TEST(test_duplicate_detection_is_conservative);
    RUN_TEST(test_duplicates_are_recognised_by_train_number);
    RUN_TEST(test_train_numbers_are_compared_with_care);
    RUN_TEST(test_duplicate_keeps_the_real_time_copy);
    RUN_TEST(test_hafas_departures_are_read);
    RUN_TEST(test_cancelled_hafas_departure_uses_the_timetable);
    RUN_TEST(test_entries_without_a_time_are_skipped);
    RUN_TEST(test_unexpected_shapes_are_errors);
    RUN_TEST(test_reading_stops_when_the_visitor_has_enough);
    RUN_TEST(test_station_filter_picks_lines_and_drops_destinations);
    RUN_TEST(test_long_distance_trains_are_chosen_by_kind);
    RUN_TEST(test_station_filter_narrows_the_request);
    RUN_TEST(test_station_filter_shape_is_checked);
    RUN_TEST(test_lines_of_a_station_are_collected);
    RUN_TEST(test_labels_are_cut_on_character_boundaries);
    RUN_TEST(test_labels_never_lose_part_of_a_number);
    RUN_TEST(test_overlong_and_malformed_text_stays_valid);
    RUN_TEST(test_absurd_delays_are_ignored);
    RUN_TEST(test_merged_board_keeps_the_earliest);
    RUN_TEST(test_board_moves_on_between_fetches);
    RUN_TEST(test_board_keeps_each_stations_share);
    RUN_TEST(test_board_leaves_out_what_cannot_be_reached);
    RUN_TEST(test_board_respects_its_capacity);
    RUN_TEST(test_modes_map_to_products);
    RUN_TEST(test_motis_station_search);
    RUN_TEST(test_hafas_station_search);
    RUN_TEST(test_station_search_drops_what_cannot_be_saved);
    RUN_TEST(test_counterpart_is_confirmed_by_position);
    RUN_TEST(test_distance);
    return UNITY_END();
}
