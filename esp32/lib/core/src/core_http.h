#pragma once
// Request-origin checks for the device's web interface — pure, unit tested on
// the host.
//
// The portal is plain HTTP on a private network, which leaves two ways for a
// *web page the owner happens to visit* to drive the device:
//
//   Cross-site request forgery: the page submits a form to
//   http://abfahrtsmonitor.local/api/…; the browser sends it, with the stored
//   Basic-Auth credentials attached. Browsers always put an Origin header on
//   such a request, and it names the attacking page — so a state-changing
//   request whose Origin does not match the Host it was sent to is refused.
//
//   DNS rebinding: the page's own domain is re-pointed at the device's IP, so
//   to the browser the request is same-origin. The Host header then still
//   names the attacker's domain — so requests are only served for the names
//   and addresses the device actually goes by.

#include <stddef.h>

namespace core {

// Copy the host part of a Host header or URL authority ("Name.local:80",
// "[::1]:80", "192.168.4.1") into `out`, lower-cased, without port and
// without a trailing dot. Returns false if it does not fit or is empty.
bool normalizeHost(const char* authority, char* out, size_t outSize);

// Is the Host header one of the names this device answers to?
// `allowed` entries are compared case-insensitively, ports ignored; empty or
// null entries are skipped.
bool isAllowedHost(const char* hostHeader, const char* const* allowed, int allowedCount);

// Does an Origin (or Referer) header point at the same host and port as the
// Host header of the request it came with? Only http is accepted, since that
// is all the device serves. "null" and anything unparseable do not match.
bool isSameOrigin(const char* originOrReferer, const char* hostHeader);

// The decision for a state-changing request:
//   - an Origin header, if present, must match;
//   - otherwise a Referer, if present, must match;
//   - with neither, the request did not come from a browser page (curl,
//     scripts, Home Assistant) and is allowed — it still needs the password.
bool isTrustedOrigin(const char* origin, const char* referer, const char* hostHeader);

}  // namespace core
