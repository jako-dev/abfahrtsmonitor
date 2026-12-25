#pragma once
#include <stddef.h>
#include <stdint.h>

// The configuration page served at http://192.168.4.1/ in setup mode and at
// the device's address once it is on the network.
//
// The page itself lives in esp32/web/portal.html — a real HTML file an editor
// can highlight and a browser can open — and is embedded into the firmware
// image at build time (board_build.embed_txtfiles in platformio.ini). These
// are the linker symbols for that embedded copy.
extern const uint8_t PORTAL_HTML_START[] asm("_binary_web_portal_html_start");
extern const uint8_t PORTAL_HTML_END[]   asm("_binary_web_portal_html_end");

// embed_txtfiles appends a terminating NUL, which is not part of the page.
inline size_t portalHtmlLength() {
    return (size_t)(PORTAL_HTML_END - PORTAL_HTML_START) - 1;
}
