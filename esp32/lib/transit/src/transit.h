#pragma once
// Transit data sources for the departure board: which services the firmware
// can ask, how each request is spelled, and how each answer is read.
//
// Two vocabularies are spoken:
//
//   HafasRest   the transport.rest endpoints (BVG, VBB)
//   Motis       Transitous, a community-run MOTIS instance
//
// Everything in here is pure logic with no Arduino or ESP-IDF dependency, so
// it is unit tested on the host against recorded responses (test/test_transit).
// main.cpp owns the sockets; this owns the URLs and the JSON.

#include <ArduinoJson.h>
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace transit {

// ===== Providers =====

enum class Dialect : uint8_t { HafasRest, Motis };

struct Provider {
    const char* host;             // also the value stored in the settings
    const char* pathPrefix;       // "" or "/something": where the service's API
                                  // is mounted on that host
    const char* label;            // shown in the configuration page (German)
    Dialect dialect;
    uint32_t refreshMs;           // how often the board polls this source
    const char* attributionText;  // nullptr: nothing has to be credited
    const char* attributionUrl;
    const char* note;             // nullptr, or what a user should know before
                                  // choosing this source (German, for the page)
};

// The table holds BVG, VBB and Transitous. A build can add one more row, a
// MOTIS server of its own, without touching the code:
//
//   -D TRANSIT_CUSTOM_HOST='"motis.example.org"'     required, switches it on
//   -D TRANSIT_CUSTOM_PATH='"/transit"'              default ""
//   -D TRANSIT_CUSTOM_LABEL='"Mein Server"'          default "Eigener Server"
//   -D TRANSIT_CUSTOM_REFRESH_MS=30000               default 30000
//   -D TRANSIT_CUSTOM_CREDIT='"Daten: …"'            default none; with
//   -D TRANSIT_CUSTOM_CREDIT_URL='"https://…"'       both set, the page links it
//
// The address is fixed at build time on purpose: the device only ever
// contacts hosts its firmware names, never one a request handed it.
size_t providerCount();
const Provider& providerAt(size_t index);

// nullptr for a host that is not in the table. Callers fall back to
// defaultProvider(), so a setting saved by another firmware version degrades
// instead of pointing the device at an arbitrary host.
const Provider* findProvider(const char* host);
const Provider& defaultProvider();

// ===== Stations =====

// A missing coordinate is stored as NaN.
bool hasPosition(float lat, float lon);

// transport.rest uses bare numeric HAFAS IDs ("900100003"); MOTIS uses the
// source dataset's ID behind a feed tag ("de-DELFI_de:11000:900100003"). A
// station saved against one resolves to nothing on the other.
bool idFitsDialect(const char* id, Dialect dialect);

double distanceMeters(double lat1, double lon1, double lat2, double lon2);

// ===== Requests =====

struct Filters {
    bool suburban = true;
    bool subway = true;
    bool tram = true;
    bool bus = true;
    bool ferry = true;
    bool express = true;
    bool regional = true;

    bool all() const { return suburban && subway && tram && bus && ferry && express && regional; }
    bool any() const { return suburban || subway || tram || bus || ferry || express || regional; }
    bool operator==(const Filters& other) const {
        return suburban == other.suburban && subway == other.subway && tram == other.tram &&
               bus == other.bus && ferry == other.ferry && express == other.express &&
               regional == other.regional;
    }
};

std::string urlEncode(const char* text);

// Stop search by name. A known position biases MOTIS towards it, which is
// what lets a saved station be found again under another source's naming.
std::string stationSearchUrl(const Provider& provider, const char* query, int maxResults,
                             float nearLat, float nearLon);

enum class StopLookup : uint8_t {
    ById,        // the normal case
    ByPosition   // MOTIS only: ask for the stop at a coordinate instead
};

// Radius for StopLookup::ByPosition. Small on purpose: MOTIS adds the stops
// it considers equivalent (same parent, same name) by itself, so this only
// has to land on the stop that was saved.
constexpr int POSITION_LOOKUP_RADIUS_M = 100;

// Departure board for one stop.
//
//   count          how many departures to ask for
//   fromEpoch      earliest departure wanted (Unix time), 0 for "now". Asking
//                  from "now plus the walk" is what keeps a board full when
//                  everything in the next few minutes is out of reach.
//   windowMinutes  how far past fromEpoch to look. transport.rest needs a
//                  window; MOTIS returns the next `count` however far off
//                  they are and ignores it.
//
// Returns an empty string when the request cannot be expressed: no transport
// type switched on, ByPosition without a position, or ByPosition on a dialect
// that has no such lookup.
std::string departuresUrl(const Provider& provider, const char* stationId, float lat, float lon,
                          const Filters& filters, int count, int64_t fromEpoch, int windowMinutes,
                          StopLookup lookup = StopLookup::ById);

// ===== Departures =====

constexpr size_t LINE_BYTES = 24;
constexpr size_t DIRECTION_BYTES = 72;
constexpr size_t PRODUCT_BYTES = 12;
// The badge is drawn in front of the destination; a longer label would leave
// too little room for it on a 128 px row. Nine holds a long-distance train
// with its number ("ICE 1005", "EC 60458").
constexpr size_t LINE_MAX_GLYPHS = 9;

struct Departure {
    char line[LINE_BYTES];            // what is printed on the badge
    char direction[DIRECTION_BYTES];
    char product[PRODUCT_BYTES];      // suburban|subway|tram|bus|ferry|express|regional, or ""
    int64_t when;                     // Unix time: real-time where the source has it,
                                      // the timetable time for a cancelled run
    int64_t plannedWhen;              // 0 if the source did not say
    int32_t delaySeconds;
    bool cancelled;
    bool realTime;
    bool bareNumber;                  // `line` is the number of this one train, without
                                      // the name of a line or of a kind of train
    float destLat;                    // NaN if unknown; only used to spot duplicates
    float destLon;
    uint32_t runNumber;               // the digits of the train number, 0 if the source
                                      // has none; only used to spot duplicates
    uint16_t runTag;                  // ...and its letters, as a tag to compare; 0 if none
    // Not from the source: filled in by whoever merges several stations into
    // one board, read by selectBoard(). parseDeparture() leaves both 0.
    uint8_t station;                  // which of the board's stations this leaves from
    uint8_t walkMinutes;              // how long it takes to get there
};

// Which fields of one departure are kept while an answer is read.
void departureFilter(Dialect dialect, JsonDocument& filter);

// One departure as the service sent it, reduced to those fields. False for an
// entry without a usable time: a row that cannot say when it leaves would
// otherwise be drawn as leaving now.
bool parseDeparture(Dialect dialect, JsonObjectConst item, Departure& out);

// The name of the list the departures stand in, quotes included.
const char* departureListKey(Dialect dialect);

enum class ReadResult : uint8_t {
    Complete,   // read to the end of the list
    Stopped,    // the visitor had enough
    Malformed   // no list of departures, or it breaks off
};

// Read a departures answer one entry at a time and hand each to
// `visit(const Departure&)`, in the order the source sent them, until it
// returns false. Only one entry is ever held in memory, so a long answer
// (a busy stop of which only one line is wanted) costs time but no heap.
//
// TReader is what ArduinoJson calls a custom reader: `int read()` returns the
// next byte or -1, `size_t readBytes(char*, size_t)` reads several. main.cpp
// wraps a Stream in one, the tests a string.
template <typename TReader, typename TVisitor>
ReadResult readDepartures(Dialect dialect, TReader& in, TVisitor visit) {
    // Find the list. The key starts with a quote and has none inside until
    // its last character, so a mismatch can only restart at the current byte.
    const char* const key = departureListKey(dialect);
    size_t matched = 0;
    while (key[matched] != '\0') {
        const int c = in.read();
        if (c < 0) return ReadResult::Malformed;
        if (c == key[matched]) matched++;
        else matched = (c == key[0]) ? 1 : 0;
    }
    auto next = [&in]() {
        int c;
        do { c = in.read(); } while (c == ' ' || c == '\t' || c == '\r' || c == '\n');
        return c;
    };
    if (next() != ':' || next() != '[') return ReadResult::Malformed;

    JsonDocument filter;
    departureFilter(dialect, filter);
    // The first byte of an entry is read here, to tell an empty list from
    // one that has something in it, and given back to the parser.
    struct PutBack {
        TReader& in;
        int held;
        int read() {
            if (held < 0) return in.read();
            const int c = held;
            held = -1;
            return c;
        }
        size_t readBytes(char* buffer, size_t length) {
            size_t n = 0;
            for (; n < length; n++) {
                const int c = read();
                if (c < 0) break;
                buffer[n] = (char)c;
            }
            return n;
        }
    };
    int c = next();
    if (c == ']') return ReadResult::Complete;
    for (;;) {
        if (c != '{') return ReadResult::Malformed;
        PutBack entry{in, c};
        JsonDocument doc;
        if (deserializeJson(doc, entry, DeserializationOption::Filter(filter))) return ReadResult::Malformed;
        Departure departure;
        if (parseDeparture(dialect, doc.as<JsonObjectConst>(), departure) && !visit(departure)) {
            return ReadResult::Stopped;
        }
        c = next();
        if (c == ']') return ReadResult::Complete;
        if (c != ',') return ReadResult::Malformed;
        c = next();
    }
}

// ===== What a station shows =====

// The lines and destinations the owner picked for one station. Kept as the
// two texts that are stored and sent by the configuration page:
//
//   lines    one line per row, "U2<TAB>subway" (the product may be missing).
//            Only these are shown; empty: every line.
//   hidden   one destination per row, "U2<TAB>Pankow<TAB>subway" (the product
//            may be missing). These are left out.
//
// A long-distance train carries a number that is its own ("ICE 542") and has
// none tomorrow, so these are chosen by their kind: "ICE<TAB>express".
//
// Lines are chosen, destinations are ruled out, on purpose: a service that
// ends short of its usual terminus has a destination nobody has seen before,
// and it has to show up. Hiding a train by accident is a missed train.
struct StationFilter {
    std::string lines;
    std::string hidden;

    bool empty() const { return lines.empty() && hidden.empty(); }
    bool shows(const Departure& departure) const;
    // The transport types worth asking for: those of `base` that one of the
    // chosen lines has. `base` itself if no line is chosen or one of them
    // does not say what it is.
    Filters narrow(const Filters& base) const;
};
constexpr size_t FILTER_LINES_MAX = 512;    // bytes
constexpr size_t FILTER_HIDDEN_MAX = 1024;  // bytes

// Can the two texts be stored as a StationFilter? Checks length and shape.
bool isValidStationFilter(const char* lines, const char* hidden);

// Collects which lines leave from a station and where to, for the page that
// lets the owner choose among them.
class LineCollector {
public:
    void add(const Departure& departure);
    // [{"line":"U2","product":"subway","directions":["Pankow","Ruhleben"]}]
    void write(JsonDocument& out) const;

private:
    static constexpr size_t MAX_LINES = 80;
    static constexpr size_t MAX_DIRECTIONS = 12;  // per line
    struct Line {
        std::string name;
        std::string product;
        std::vector<std::string> directions;
    };
    std::vector<Line> lines_;
};

// Transitous merges overlapping feeds, so one train can appear twice — once
// from the operator's feed and once from the national one, with the
// destination spelled differently, cut short at the edge of a tariff zone, or
// even filed under another line. Collapses those in place, preferring the
// copy that carries real-time data. Returns the new count.
//
// Two entries are one departure when they share the timetable time and
// either the train number (for buses and trams: together with the line), or
// the line together with the destination (by name, or by where the run
// ends, to within 200 m). Anything less is left alone: showing a train
// twice is a blemish, hiding one is a missed train.
size_t dedupeDepartures(Departure* list, size_t count);

// Insert `item` into `list`, which is kept ordered by departure time and
// holds `count` of at most `capacity` entries. When the list is full the
// latest departure falls off the end — so a board merged from several
// stations keeps the next departures overall, not whichever station was
// asked first. Returns the new count.
size_t insertByTime(Departure* list, size_t count, size_t capacity, const Departure& item);

// Stations a board is merged from; selectBoard() counts per station up to here.
constexpr size_t BOARD_STATIONS_MAX = 8;

// Which of the pooled departures belong on the board at `now`.
//
// A source that is asked every two minutes cannot be the board's clock: in
// between, trains leave. So more is fetched than is shown, and the board is
// picked from that pool again and again. `pool` is ordered by time (see
// insertByTime). Per station, the first `perStation` entries are taken that
//
//   - left no longer than `departedGraceSeconds` ago, and
//   - can still be reached on foot (walkMinutes).
//
// Writes their indices into `picked`, in board order; returns how many.
size_t selectBoard(const Departure* pool, size_t count, int64_t now, int perStation,
                   int32_t departedGraceSeconds, uint8_t* picked, size_t capacity);

// MOTIS transport mode -> product key; "" for a mode the board has no
// category for (AIRPLANE, ODM, ...).
const char* productForMode(const char* mode);

// ===== Station search =====

void stationSearchFilter(Dialect dialect, JsonDocument& filter);

template <typename TInput>
DeserializationError readStationSearch(Dialect dialect, TInput&& input, JsonDocument& doc) {
    JsonDocument filter;
    stationSearchFilter(dialect, filter);
    return deserializeJson(doc, input, DeserializationOption::Filter(filter));
}

// Rewrite either dialect's search result into the one shape the
// configuration page reads:
//
//   [{"type":"stop","id":"…","name":"…","detail":"…","lat":52.5,"lon":13.4}]
//
// `detail` is the town for MOTIS hits whose name does not already say it —
// nationwide, "Hauptbahnhof" alone is not an answer. `lat`/`lon` are left out
// when the source did not send them. Returns the number of stops written.
//
// `out` may refer to strings held by `raw`: keep `raw` alive while it is used.
size_t normalizeStations(Dialect dialect, const JsonDocument& raw, JsonDocument& out, size_t maxResults);

// How far apart two sources may place the same station and still be believed.
constexpr double COUNTERPART_RADIUS_M = 1000.0;

// Which of the normalised search results is the station that was saved?
//
// With a known position: the best-ranked hit within COUNTERPART_RADIUS_M of
// it. The search ranks by name, the position confirms it is the same place —
// a first hit in another town is refused rather than silently adopted.
// Without one (stations saved before positions were stored): the first hit.
//
// Returns the index into `stations`, or -1 if none qualifies.
int pickCounterpart(JsonArrayConst stations, float lat, float lon);

}  // namespace transit
