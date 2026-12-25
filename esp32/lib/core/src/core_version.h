#pragma once
// Firmware version comparison — pure, unit tested on the host.

namespace core {

// Compare two versions of the form "1.2.3" (a leading "v" and a trailing
// "-suffix" are tolerated; missing parts count as 0).
// Returns <0, 0 or >0 like strcmp. A pre-release suffix sorts *before* the
// same version without one, so 1.2.0-rc1 < 1.2.0.
int compareVersions(const char* a, const char* b);

// True only when `candidate` is strictly newer than `current`. Anything that
// does not parse as a version is never an update: offering a malformed tag
// as an upgrade is how a device ends up on something it cannot get off.
bool isNewerVersion(const char* candidate, const char* current);

// Does the text start with something that parses as a version?
bool isValidVersion(const char* text);

}  // namespace core
