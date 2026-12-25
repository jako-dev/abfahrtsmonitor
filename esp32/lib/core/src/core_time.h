#pragma once
// Pure time helpers — no Arduino or ESP-IDF dependency, so they are unit
// tested on the host (see test/test_core).

#include <stdint.h>

namespace core {

// Days between 1970-01-01 and the given proleptic Gregorian date.
int64_t daysFromCivil(int year, int month, int day);

// Parse an ISO 8601 timestamp such as "2026-05-06T13:09:00+02:00",
// "2026-05-06T11:09:00Z" or "2026-05-06T11:09:00.123Z" into Unix time.
//
// The offset in the string is authoritative. Deliberately does not go through
// mktime()/localtime(): those depend on the process time zone and on DST
// rules, which is exactly how a departure ends up an hour off in summer.
// A timestamp without any offset is read as UTC.
//
// Returns false (and leaves *epochOut untouched) on anything malformed.
bool parseIso8601(const char* text, int64_t* epochOut);

// Whole minutes from `now` until `when`, never negative.
int minutesUntil(int64_t when, int64_t now);

// Is this a plausible wall-clock time? Before SNTP has answered, the ESP32
// counts from 1970, and departure maths against that is nonsense.
bool isPlausibleEpoch(int64_t epoch);

}  // namespace core
