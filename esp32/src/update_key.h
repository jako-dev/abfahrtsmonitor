#pragma once
// Public key that firmware updates must be signed with.
//
// Empty (as shipped in this repository): updates are accepted unsigned. The
// download is still verified against the server's TLS certificate and the
// checksum in the release manifest.
//
// With a key: the device installs only firmware whose signature matches —
// online updates and manual uploads alike. How to create the key pair and
// where the private half goes is described in docs/firmware-updates.md.
// Only ever put the PUBLIC key here.
static const char UPDATE_PUBLIC_KEY_PEM[] = "";
