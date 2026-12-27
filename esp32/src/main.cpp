/**
 * BVG Departure Display - ESP32 Firmware
 * 
 * Features:
 * - HUB75 LED Matrix (128x32) on an ESP32 DevKit or an Adafruit
 *   MatrixPortal S3 (src/board.h)
 * - WiFi captive portal for initial setup
 * - Web interface for station configuration
 * - Real-time departure data from BVG, VBB or Transitous (see lib/transit)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ESPAsyncWebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <Update.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <ESPmDNS.h>
#include <mbedtls/sha256.h>
#include <atomic>
#include <functional>
#include <memory>
#include <string>

#include "config.h"
#include "core_board_note.h"
#include "core_buttons.h"
#include "core_http.h"
#include "core_image.h"
#include "core_manifest.h"
#include "core_power.h"
#include "core_time.h"
#include "core_version.h"
#include "display.h"
#include "fw_verify.h"
#include "panel.h"
#include "update_key.h"
#include "transit.h"
#include "web_portal.h"

// ===== Which board this is =====
// Every image of this firmware names the board it was built for at a fixed
// place near its start, and a device installs an image only if that name is
// its own (lib/core/src/core_image.h). ESP-IDF's linker script keeps the
// section ".rodata_custom_desc" directly behind the application description
// for exactly this kind of thing. The release workflow checks every image it
// builds for the marker (tools/check_image_board.py).
extern "C" {
extern const core::BoardMarker abfahrtsmonitorBoardMarker;
__attribute__((section(".rodata_custom_desc"), used))
const core::BoardMarker abfahrtsmonitorBoardMarker = {CORE_BOARD_MARKER_MAGIC, BOARD_ID};
}

// The board ID, read from the marker rather than from the macro: the device
// then tells images apart by the very bytes an image is judged by, and the
// marker cannot be dropped from the image as unused.
static const char* boardId() {
    const core::BoardMarker* volatile marker = &abfahrtsmonitorBoardMarker;
    return marker->board;
}

// ===== Globals =====
AsyncWebServer server(80);
DNSServer dnsServer;
Preferences prefs;

// State
enum AppMode { MODE_AP_SETUP, MODE_RUNNING };
AppMode appMode = MODE_AP_SETUP;

struct Station {
    String id;
    String name;
    int walkTime;  // Minutes to walk to this station
    // Where the stop is, NAN if unknown (stations saved before positions were
    // stored). An ID only means something to the source it came from; the
    // position is what lets the same stop be found again on another one.
    float lat = NAN;
    float lon = NAN;
    // Which lines and destinations of this stop the board shows; empty: all.
    transit::StationFilter filter;
    // Not persisted: the active source answered "no such stop" for this ID,
    // and the board is being fetched by position instead. See fetchDepartures().
    bool idStale = false;
};

struct Departure {
    String lineName;
    String direction;
    String product;
    int minutesUntil;   // brought up to date once a second, see showBoard()
    int delaySeconds;
    bool cancelled;
    time_t when = 0;  // Unix time of the departure; minutesUntil is derived from it
};

Station stations[MAX_STATIONS];
int stationCount = 0;
int activeStationIdx = 0;
Departure departures[BVG_MAX_DEPARTURES];
int departureCount = 0;
int depCountSetting = 6;
bool scrollEnabled = false;       // Off: the display shows the next departures only
int scrollSpeedSetting = 3000;    // ms between scroll steps

String wifiSSID = "";
String wifiPassword = "";
unsigned long lastFetchTime = 0;

// Night mode: when it is night on which day, and what the display does then
bool sleepEnabled = false;
core::NightPlan nightPlan;
bool nightDim = false;    // dim the display at night instead of switching it off
int nightBrightness = 15;
// The on/off switch and the night plan together. Being switched off is not
// stored: after a power cut the display is on again.
core::PowerSwitch power;

// Brightness
int brightnessSetting = 80;  // 0-255
// Set by the web server task when the brightness was changed; loop() puts it
// on the panel. Only loop() talks to the panel (see presentFrame()).
volatile bool brightnessDirty = false;

// The display hangs upside down. PANEL_ROTATE_180 (build flag) decides for a
// device nobody has set this on yet.
#ifdef PANEL_ROTATE_180
#define ROTATE_DEFAULT true
#else
#define ROTATE_DEFAULT false
#endif
volatile bool rotateDisplay = ROTATE_DEFAULT;

// The test picture runs from this moment on (millis()), 0: it does not.
// Started and stopped by the web server task, ended by loop().
volatile unsigned long testPictureSince = 0;
#define TEST_PICTURE_STEP 4000   // ms per picture
#define TEST_PICTURE_ROUNDS 2

// What the last round of departure requests came to, for the message on an
// empty board. Only loop() writes it.
enum class Round : uint8_t { None, Answered, Failed };
Round lastRound = Round::None;

// ===== Display =====
// Everything is drawn into `frame` and copied to the panel by presentFrame();
// nothing else writes to the panel, and only loop() and what it calls does
// so. `shownFrame` is what the panel shows right now. It is also what
// /api/screen hands to the portal's live preview, from the web server task —
// frameLock keeps that copy and loop() apart.
display::Frame frame;
display::Frame shownFrame;
SemaphoreHandle_t frameLock = nullptr;

// ===== Who may touch the shared state when =====
// Two tasks run this firmware's code: loop() and the web server's network
// task, which calls the request handlers. Both read and change the same
// stations, settings and job hand-over, much of it Strings — and a String
// that one task reallocates while the other reads it is a crash, not a
// glitch. stateLock makes them take turns:
//
//  - loop() holds it for a whole pass, except while it waits: for the
//    network (transitGet, the update download) or in idle(). Code on that
//    side works from copies taken before the wait, so the state may change
//    under it without harm.
//  - every request handler holds it from start to finish (StateGuard).
//    Handlers never wait for the network, so loop() is held up for
//    milliseconds at most.
//
// Order when both locks are needed: stateLock first, then frameLock.
// The firmware upload's chunk handler takes neither; it only touches the
// upload's own variables and the flash.
SemaphoreHandle_t stateLock = nullptr;

struct StateGuard {
    StateGuard() { xSemaphoreTakeRecursive(stateLock, portMAX_DELAY); }
    ~StateGuard() { xSemaphoreGiveRecursive(stateLock); }
    StateGuard(const StateGuard&) = delete;
    StateGuard& operator=(const StateGuard&) = delete;
};

// Lets the other task in for as long as this object lives. Does nothing when
// the caller does not hold the lock (setup(), or already inside a release).
struct StateRelease {
    bool released;
    StateRelease() : released(xSemaphoreGiveRecursive(stateLock) == pdTRUE) {}
    ~StateRelease() { if (released) xSemaphoreTakeRecursive(stateLock, portMAX_DELAY); }
    StateRelease(const StateRelease&) = delete;
    StateRelease& operator=(const StateRelease&) = delete;
};

// delay() for loop(): waits without keeping the request handlers out.
void idle(uint32_t ms) {
    StateRelease release;
    delay(ms);
}
static_assert(display::kWidth == MATRIX_WIDTH && display::kHeight == MATRIX_HEIGHT,
              "the designs in lib/display are laid out for exactly this panel size");

// Design, colour and options, chosen in the portal's "Design" card.
display::Settings displaySettings;
// presentFrame() writes only the pixels that changed. Every so often it
// writes all of them, so that panel and `shownFrame` cannot drift apart for
// longer than this, whatever the cause.
#define PANEL_REFRESH_INTERVAL 5000
// /api/screen copies the picture for its response (8 KB, plus about 6 KB the
// web server needs to send it). It only does so while this much memory is
// free in one piece, so that the preview never takes the memory a departure
// request needs at the same moment (a TLS connection asks for about 17 KB in
// one piece).
#define SCREEN_MIN_FREE_BLOCK 32768

// Departure source. Which services exist and how each one is spoken to lives
// in lib/transit; this file owns the sockets. `apiHost` is the stored setting,
// `activeProvider` the table row it resolves to. The rows are constants and
// the pointer is swapped in a single write, so loop() can read it while a web
// handler changes it.
String apiHost = TRANSIT_DEFAULT_HOST;
const transit::Provider* activeProvider = &transit::defaultProvider();

// Transport type filters — mirrors the web app's filter set so the ESP32
// board and the browser show the same lines when both are configured.
using TransportFilters = transit::Filters;
TransportFilters filters;

// ===== Config Page Authentication =====
// HTTP Basic Auth for the config page and every API endpoint. A new device
// asks for the password during first-time setup; a device set up with older
// firmware stays open until its owner sets one in the "Sicherheit" card.
#define AUTH_USERNAME "admin"
#define AUTH_MIN_PASSWORD_LENGTH 8
#define AUTH_MAX_PASSWORD_LENGTH 64
bool authEnabled = false;
String authPassword = "";

// Stale data tracking
unsigned long lastSuccessfulFetch = 0;  // millis() of last successful API response
#define STALE_DATA_THRESHOLD 300000     // 5 minutes in ms

// Buttons: which ones there are is the board's business (board.h), what they
// do is in core_buttons.h. A timer reads them, because loop() stands still
// for seconds while it talks to a departure service and would miss a tap;
// loop() does what they ask for (handleButtons()).
#define RESET_HOLD_TIME 5000     // Hold 5 seconds to factory reset
#define BUTTON_POLL_INTERVAL 10  // ms
std::atomic<uint8_t> toggleTaps{0};
std::atomic<uint8_t> dimTaps{0};
std::atomic<uint32_t> resetHeldFor{0};
core::ResetCountdown resetCountdown(RESET_HOLD_TIME);  // loop() only

// ===== Deferred work =====
// AsyncWebServer callbacks run on the AsyncTCP task. That task has a small
// stack and must never block: an HTTPS request there stalls every other
// connection for the duration of the TLS handshake and can overflow the stack.
// Handlers therefore queue the work and loop() carries it out.
enum JobType { JOB_NONE, JOB_STATION_SEARCH, JOB_STATION_LINES, JOB_FIRMWARE_CHECK, JOB_FIRMWARE_UPDATE, JOB_STATION_REMAP };
JobType jobType = JOB_NONE;
String jobParam;
String jobResult;
int jobHttpCode = 0;
bool jobFinished = false;
unsigned long jobFinishedAt = 0;
#define JOB_RESULT_TTL 60000  // ms a finished result is kept if nobody polls

// What JOB_STATION_REMAP found for one saved station: its counterpart on the
// active source, if there is one. loop() fills these in; the /api/job handler
// applies them, so the station list is only ever written on the web task.
struct RemapProposal {
    enum Outcome { FAILED, UNMATCHED, MATCHED };
    String fromId;   // the station this is for, by the ID it was saved under
    String id;       // the counterpart
    String name;
    float lat = NAN;
    float lon = NAN;
    Outcome outcome = FAILED;
};
RemapProposal remapProposals[MAX_STATIONS];
int remapProposalCount = 0;
const transit::Provider* remapProvider = nullptr;  // the source they were looked up on

// Reboots are also deferred, so the HTTP response is actually flushed first.
unsigned long pendingRebootAt = 0;
bool pendingFactoryReset = false;
#define REBOOT_DELAY 800  // ms to let the response drain before restarting

// ===== Firmware update state =====
// Root certificates (Mozilla's list) that ship inside the ESP32 Arduino core.
// Every HTTPS request of the update path is verified against them.
extern const uint8_t CA_BUNDLE_START[] asm("_binary_x509_crt_bundle_start");

// Progress of an online update, reported by /api/firmware/status. Written by
// loop(), read by the web server task; plain words and pointers to string
// literals only, so a torn read cannot happen.
enum FwState { FW_IDLE, FW_CHECKING, FW_DOWNLOADING, FW_VERIFYING, FW_INSTALLED, FW_FAILED };
volatile FwState fwState = FW_IDLE;
volatile int fwProgress = 0;                 // percent
const char* volatile fwError = "";           // machine-readable reason

// Manual upload (/api/firmware/upload)
// One upload at a time. The server handles several connections at once, so
// everything below belongs to one request: the one that began the upload.
// A request that arrives meanwhile is turned away (see the handler).
AsyncWebServerRequest* uploadOwner = nullptr;  // null: no upload in progress
const char* uploadError = nullptr;           // set when the upload must be refused
uint8_t uploadSignature[FW_MAX_SIGNATURE_SIZE];
size_t uploadSignatureLength = 0;
mbedtls_sha256_context uploadSha;
// The beginning of the uploaded image is held back here until it has shown
// that the image is for this board; only then does anything go to flash.
core::ImageHead uploadHead;
bool uploadWriting = false;                  // the image passed and is being written

// Set at the start of each /api/firmware/upload request once checkAuth()
// passes; both of that endpoint's callbacks consult it (see the handler).
bool otaUploadAuthorized = false;

// Marks a request whose upload was turned away because another one was
// under way. A request attribute, so it lasts exactly as long as the request;
// the server finds attributes by the address of the name, hence one array.
static const char UPLOAD_TURNED_AWAY[] = "upload-turned-away";

// Gives up the image the upload has been writing, if any. Only ever its own:
// an online update in loop() goes through the same Update object and must
// not be aborted from here.
static void abandonUploadedImage() {
    if (uploadWriting && Update.isRunning()) Update.abort();
    uploadWriting = false;
}

unsigned long lastScrollTime = 0;
unsigned long lastWifiCheck = 0;
int scrollOffset = 0;
bool ntpSynced = false;

// ===== Forward Declarations =====
void setupMatrix();
static void printFirmwareLine();
static void printPanelLine();
void applyBrightness();
void setupAP();
void setupWebServer();
void connectWiFi();
void checkWiFiReconnect();
void enterRunningMode();
void superviseUpdate();
bool timeIsValid();
void syncNTP();
void fetchDepartures();
void refreshBoard();
void selectProvider(const String& host);
void presentFrame();
void renderDisplay(bool steady = false);
void showSteadyFrame();
void renderSetupScreen();
void renderTextCentered(const char* text, uint16_t color);
bool renderTestPicture();
bool renderResetCountdown();
void setupButtons();
void handleButtons();
void updatePower();
void loadSettings();
void saveSettings();
void factoryReset();
void processPendingJob();
void runStationSearch();
void runStationLines();
void runStationRemap();
String applyStationRemap();
void runFirmwareCheck();
void runFirmwareUpdate();
bool checkAuth(AsyncWebServerRequest* request);
bool guardWrite(AsyncWebServerRequest* request);
String portalUrl();
float formCoordinate(AsyncWebServerRequest* request, const char* name);

// ===== Setup =====
void setup() {
    Serial.begin(115200);
    Serial.println("\n=== Abfahrtsmonitor Starting ===");
    printFirmwareLine();

    setupButtons();
    setupMatrix();
    loadSettings();
    applyBrightness();

    if (wifiSSID.length() > 0) {
        // Try connecting to saved WiFi
        const char* const lines[] = { "Verbinde mit WLAN", wifiSSID.c_str() };
        display::drawMessage(frame, lines, 2, display::messageColor(displaySettings));
        presentFrame();
        connectWiFi();
    }

    if (WiFi.status() == WL_CONNECTED) {
        enterRunningMode();
    } else {
        // No network (yet): open the setup hotspot. With saved credentials the
        // station side keeps trying in the background (see loop()), so a
        // router that was merely slower to boot than we were does not leave
        // the device stuck in setup mode until someone power-cycles it.
        appMode = MODE_AP_SETUP;
        setupAP();
    }

    setupWebServer();

    // Enable hardware watchdog (60 second timeout).
    // The init signature changed in ESP-IDF 5 / arduino-esp32 3.x.
#if ESP_IDF_VERSION_MAJOR >= 5
    esp_task_wdt_config_t wdtConfig = {
        .timeout_ms = 60000,
        .idle_core_mask = 0,
        .trigger_panic = true
    };
    esp_task_wdt_init(&wdtConfig);
#else
    esp_task_wdt_init(60, true);
#endif
    esp_task_wdt_add(NULL);

    Serial.println("Setup complete. Mode: " + String(appMode == MODE_AP_SETUP ? "AP Setup" : "Running"));
}

// ===== Loop =====
static void loopPass();

void loop() {
    StateGuard state;
    loopPass();
}

static void loopPass() {
    // Feed watchdog
    esp_task_wdt_reset();

    // Deferred reboot requested by a web handler
    if (pendingRebootAt != 0 && millis() >= pendingRebootAt) {
        pendingRebootAt = 0;
        if (pendingFactoryReset) factoryReset();
        else ESP.restart();
    }

#if ARDUINO_USB_CDC_ON_BOOT
    // The serial port of this board is the chip's own USB. Whatever is
    // printed while no monitor is connected is lost, and that always includes
    // the first moments after a start: say those lines again once one is.
    static bool monitorConnected = false;
    const bool monitorNow = (bool)Serial;
    if (monitorNow && !monitorConnected) {
        printFirmwareLine();
        printPanelLine();
    }
    monitorConnected = monitorNow;
#endif

    // A brightness chosen in the portal
    if (brightnessDirty) {
        brightnessDirty = false;
        applyBrightness();
    }

    // Network work handed over by the (non-blocking) web handlers
    processPendingJob();

    handleButtons();

    superviseUpdate();

    if (appMode == MODE_AP_SETUP) {
        dnsServer.processNextRequest();
        if (WiFi.status() == WL_CONNECTED) {
            // The saved network came back: leave setup mode.
            dnsServer.stop();
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_STA);
            enterRunningMode();
            return;
        }
        // Retrying makes the radio leave the hotspot's channel for a moment,
        // so hold off while somebody is connected to it and configuring.
        if (wifiSSID.length() > 0 && WiFi.softAPgetStationNum() == 0 &&
            millis() - lastWifiCheck >= WIFI_RETRY_INTERVAL) {
            lastWifiCheck = millis();
            Serial.println("[WiFi] Retrying saved network");
            WiFi.begin(wifiSSID.c_str(), wifiPassword.c_str());
        }
        if (!renderTestPicture()) renderSetupScreen();
        idle(100);
        return;
    }

    // Running mode
    unsigned long now = millis();

    // Check WiFi connectivity every 30s
    if (now - lastWifiCheck >= WIFI_RETRY_INTERVAL) {
        checkWiFiReconnect();
        lastWifiCheck = now;
    }

    // The clock is set by SNTP in the background; pick it up whenever it
    // arrives, however long after boot that is.
    if (!ntpSynced && timeIsValid()) {
        ntpSynced = true;
        lastFetchTime = 0;
        Serial.println("[NTP] Time set");
    }

    updatePower();

    // Somebody is checking the wiring: that picture and nothing else, also
    // on a display that would be dark now.
    if (renderTestPicture()) {
        idle(50);
        return;
    }

    // Skip fetch and render while the display is off. The panel stays dark,
    // also after something else has drawn on it (the progress of an update
    // that failed).
    if (power.isDark()) {
        if (!renderResetCountdown()) {
            frame.clear();
            presentFrame();
        }
        idle(50);
        return;
    }

    // Fetch departures periodically. How often depends on the source: the
    // interval is part of its entry in lib/transit.
    if (now - lastFetchTime >= activeProvider->refreshMs || lastFetchTime == 0) {
        // Stamped before the round, not after it. A handler asks for a
        // refresh by zeroing this, and a round takes seconds: stamped
        // afterwards, a request made meanwhile would be overwritten, and the
        // round, working on what it read at its start, would not have seen
        // the change either.
        lastFetchTime = now;
        if (WiFi.status() == WL_CONNECTED && ntpSynced) {
            showSteadyFrame();
            fetchDepartures();
        }
    }

    // Between two fetches the board runs on its own clock: minutes count
    // down, and what has left makes room for what was fetched behind it.
    static unsigned long lastMinuteRefresh = 0;
    if (now - lastMinuteRefresh >= 1000) {
        refreshBoard();
        lastMinuteRefresh = now;
    }

    // Redraw: countdown, scrolling and blinking
    if (now - lastScrollTime >= SCROLL_SPEED) {
        renderDisplay();
        lastScrollTime = now;
    }

    idle(10);
}

// ===== Matrix Setup =====
// Set when everything on the panel has to be written again, not only what
// changed: see presentFrame().
static bool panelStale = true;

// Whether the panel driver came up; /api/status reports it too.
static bool panelStarted = false;

// What /api/status and the log call the four states.
static const char* lightName(core::Light light) {
    switch (light) {
        case core::Light::Dimmed: return "dimmed";
        case core::Light::NightOff: return "night_off";
        case core::Light::Off: return "off";
        default: return "on";
    }
}

// A few words that replace the board for a moment: the answer to a button.
static String noticeText;
static unsigned long noticeSince = 0;
#define NOTICE_DURATION 1500
static void showNotice(const String& text) {
    noticeText = text;
    noticeSince = millis();
}

// The first lines of every start: which firmware this is and whether the
// panel driver runs. On a board whose serial port is the chip's own USB they
// are said again when a monitor connects (see loopPass()).
static void printFirmwareLine() {
    Serial.printf("Firmware %s for %s (%s)\n", FW_VERSION, BOARD_NAME, boardId());
}
static void printPanelLine() {
    if (panelStarted) {
        Serial.printf("[Panel] %s\n", panel::driverName());
    } else {
        Serial.printf("[Panel] %s could not start: %s\n", panel::driverName(), panel::startError());
    }
}

void setupMatrix() {
    frameLock = xSemaphoreCreateMutex();
    stateLock = xSemaphoreCreateRecursiveMutex();
    panelStarted = panel::begin();
    printPanelLine();
    panel::setBrightness(80);  // Default, overridden after loadSettings()
}

// Puts the brightness on the panel that applies right now.
void applyBrightness() {
    int value = brightnessSetting;
    // Never brighter than by day, whatever the two are set to.
    if (power.light() == core::Light::Dimmed) value = min(value, nightBrightness);
    if (panel::setBrightness((uint8_t)constrain(value, 0, 255))) panelStale = true;
}

// Follows the clock and the switch: is the display lit, dimmed or dark now?
void updatePower() {
    bool night = false;
    const time_t now = time(nullptr);
    struct tm local;
    if (sleepEnabled && ntpSynced && localtime_r(&now, &local)) {
        night = nightPlan.isNight(local.tm_wday, local.tm_hour);
    }
    power.update(night, nightDim);

    static core::Light shown = core::Light::Normal;
    const core::Light light = power.light();
    if (light == shown) return;
    const bool wasDark = (shown == core::Light::Off || shown == core::Light::NightOff);
    shown = light;
    applyBrightness();
    if (wasDark && !power.isDark()) {
        lastFetchTime = 0;  // nothing was fetched while it was dark
        lastRound = Round::None;
    }
    Serial.printf("[Display] %s\n", lightName(light));
}

// ===== Buttons =====
static void pollButtons(void*) {
    static core::Buttons buttons(UP_BUTTON_PIN >= 0);
    const bool up = UP_BUTTON_PIN >= 0 && digitalRead((uint8_t)UP_BUTTON_PIN) == LOW;
    const bool down = digitalRead(DOWN_BUTTON_PIN) == LOW;
    const uint32_t now = millis();
    switch (buttons.poll(up, down, now)) {
        case core::Buttons::Toggle: toggleTaps++; break;
        case core::Buttons::Dim: dimTaps++; break;
        case core::Buttons::None: break;
    }
    resetHeldFor = buttons.resetHeldMs(now);
}

void setupButtons() {
    if (UP_BUTTON_PIN >= 0) pinMode((uint8_t)UP_BUTTON_PIN, INPUT_PULLUP);
    pinMode(DOWN_BUTTON_PIN, INPUT_PULLUP);
    esp_timer_create_args_t args = {};
    args.callback = pollButtons;
    args.name = "buttons";
    esp_timer_handle_t timer = nullptr;
    if (esp_timer_create(&args, &timer) != ESP_OK ||
        esp_timer_start_periodic(timer, BUTTON_POLL_INTERVAL * 1000) != ESP_OK) {
        Serial.println("[Buttons] No timer, the buttons do not work");
    }
}

void handleButtons() {
    if (resetCountdown.due(resetHeldFor, millis())) factoryReset();

    // Every tap counts, also those made while loop() was busy.
    const uint8_t toggles = toggleTaps.exchange(0);
    const uint8_t dims = dimTaps.exchange(0);
    // During setup the screen says how to go on; there is nothing to switch.
    if (appMode != MODE_RUNNING) return;
    if (toggles % 2 == 1) power.toggle();

    if (dims > 0 && !power.isDark()) {
        // The brightness that is on the panel right now is the one to change.
        // The night is never brighter than the day, so steps above that
        // would change nothing.
        const bool dimmed = power.light() == core::Light::Dimmed;
        int& value = dimmed ? nightBrightness : brightnessSetting;
        const int brightest = dimmed ? min(brightnessSetting, MAX_BRIGHTNESS) : MAX_BRIGHTNESS;
        for (uint8_t i = 0; i < dims; i++) value = core::nextBrightness(value, brightest);
        applyBrightness();
        saveSettings();
        showNotice("Helligkeit " + String((value * 100 + MAX_BRIGHTNESS / 2) / MAX_BRIGHTNESS) + " %");
    }
}

// ===== WiFi =====
void setupAP() {
    // AP+STA when there is a saved network to keep retrying, AP only otherwise.
    WiFi.mode(wifiSSID.length() > 0 ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASSWORD);

    // Start DNS server for captive portal (redirect all to us)
    dnsServer.start(53, "*", WiFi.softAPIP());
    lastWifiCheck = millis();

    Serial.print("AP started. IP: ");
    Serial.println(WiFi.softAPIP());
}

// Everything that needs a network connection, run once it exists — at boot
// or later, when a network that was down at boot comes back.
void enterRunningMode() {
    appMode = MODE_RUNNING;
    lastFetchTime = 0;
    syncNTP();
    static bool mdnsStarted = false;
    if (!mdnsStarted && MDNS.begin(DEVICE_HOSTNAME)) {
        mdnsStarted = true;
        MDNS.addService("http", "tcp", 80);
        Serial.println("[mDNS] http://" DEVICE_HOSTNAME ".local");
    }
}

// ===== Update supervision =====
// A freshly installed firmware runs "on probation": the bootloader goes back
// to the previous one unless the new one confirms itself. arduino-esp32
// confirms every image before setup() runs unless this hook says otherwise,
// which would make the probation meaningless — so it is overridden here and
// the decision is taken in superviseUpdate().
extern "C" bool verifyRollbackLater() { return true; }

bool timeIsValid() {
    return core::isPlausibleEpoch((int64_t)time(nullptr));
}

bool updateOnProbation() {
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

// Confirms a new firmware once it has shown that it can do its job, and goes
// back to the previous one if it has not managed within UPDATE_PROBATION_MS.
// A crash or watchdog reset during probation makes the bootloader go back on
// its own.
//
// "Can do its job" means: joined the network and got the time, i.e. the WiFi
// and TLS-relevant parts work and the portal is reachable for another update.
// A device without saved WiFi (firmware uploaded through the setup hotspot)
// has nothing to prove beyond reaching loop() with the portal running.
void superviseUpdate() {
    static bool decided = false;
    if (decided) return;
    if (!updateOnProbation()) { decided = true; return; }

    bool healthy = (wifiSSID.length() == 0) ||
                   (WiFi.status() == WL_CONNECTED && timeIsValid());
    if (healthy) {
        esp_ota_mark_app_valid_cancel_rollback();
        decided = true;
        Serial.println("[OTA] New firmware confirmed");
    } else if (millis() > UPDATE_PROBATION_MS) {
        Serial.println("[OTA] New firmware did not get online, going back to the previous one");
        esp_ota_mark_app_invalid_rollback_and_reboot();  // does not return
        decided = true;  // only reached if there is no previous firmware
    }
}

void connectWiFi() {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(wifiSSID.c_str(), wifiPassword.c_str());
    
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_CONNECT_TIMEOUT) {
        delay(250);
        Serial.print(".");
    }
    
    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("\nWiFi connected: " + WiFi.localIP().toString());
    } else {
        Serial.println("\nWiFi connection failed");
        WiFi.disconnect();
    }
}

// Non-blocking: asks the WiFi stack to try again and returns. The result is
// picked up by the WiFi.status() checks in loop().
void checkWiFiReconnect() {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("WiFi lost, reconnecting...");
        WiFi.disconnect();
        WiFi.begin(wifiSSID.c_str(), wifiPassword.c_str());
    }
}

void syncNTP() {
    configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.nist.gov");
    Serial.print("Syncing NTP");
    for (int attempts = 0; attempts < 10 && !timeIsValid(); attempts++) {
        Serial.print(".");
        idle(500);
    }
    // No guessing: with a wrong clock every departure would be shown with a
    // wrong countdown. SNTP keeps trying in the background and loop() picks
    // the time up when it arrives.
    ntpSynced = timeIsValid();
    Serial.println(ntpSynced ? " OK" : " not yet (retrying in background)");
}

// The address the portal is canonically reached at right now.
String portalUrl() {
    IPAddress ip = (appMode == MODE_AP_SETUP) ? WiFi.softAPIP() : WiFi.localIP();
    return "http://" + ip.toString() + "/";
}

// Is the request addressed to this device by one of its own names?
// Defends against DNS rebinding — see core_http.h.
bool isOwnHost(AsyncWebServerRequest* request) {
    const String sta = WiFi.localIP().toString();
    const String ap = WiFi.softAPIP().toString();
    const char* allowed[] = {
        sta == "0.0.0.0" ? "" : sta.c_str(),
        ap == "0.0.0.0" ? "" : ap.c_str(),
        DEVICE_HOSTNAME ".local",
        DEVICE_HOSTNAME
    };
    return core::isAllowedHost(request->host().c_str(), allowed, 4);
}

// Repeated wrong passwords are slowed down: after AUTH_MAX_FAILURES with less
// than AUTH_LOCKOUT_MS between one and the next, every attempt is refused for
// AUTH_LOCKOUT_MS, so guessing over the network is limited to a handful of
// tries per minute. A correct password does not reset the count: the portal
// of a signed-in owner asks the device something every second or two, and
// would otherwise wipe out an attacker's failures as fast as they are counted.
#define AUTH_MAX_FAILURES 5
#define AUTH_LOCKOUT_MS 30000
int authFailures = 0;
unsigned long authLastFailure = 0;
unsigned long authLockedUntil = 0;  // 0 = not locked

// Gate for every page and API endpoint.
//
// 1. The request must name this device in its Host header.
// 2. If a password is set and enabled, it must be supplied.
//
// A new device asks for a password during first-time setup (see /api/wifi).
// A device that was set up before that existed keeps working without one
// until its owner sets it in the portal's "Sicherheit" card.
bool checkAuth(AsyncWebServerRequest* request) {
    if (!isOwnHost(request)) {
        // In setup mode every hostname resolves to us (captive portal), so a
        // phone's connectivity probe lands here under a foreign name. Send it
        // to the real address instead of serving content under that name.
        if (request->method() == HTTP_GET) request->redirect(portalUrl());
        else request->send(403, "application/json", "{\"ok\":false,\"msg\":\"Unknown host\"}");
        return false;
    }
    if (!authEnabled) return true;

    if (authLockedUntil != 0) {
        if ((long)(millis() - authLockedUntil) < 0) {
            request->send(429, "application/json", "{\"ok\":false,\"msg\":\"Too many attempts, try again shortly\"}");
            return false;
        }
        authLockedUntil = 0;
    }
    if (!request->authenticate(AUTH_USERNAME, authPassword.c_str())) {
        // A browser's first request carries no credentials at all; only a
        // request that tried and failed counts as an attempt.
        if (request->hasHeader("Authorization")) {
            const unsigned long now = millis();
            if (now - authLastFailure >= AUTH_LOCKOUT_MS) authFailures = 0;
            authLastFailure = now;
            if (++authFailures >= AUTH_MAX_FAILURES) {
                authFailures = 0;
                authLockedUntil = now + AUTH_LOCKOUT_MS;
                if (authLockedUntil == 0) authLockedUntil = 1;
            }
        }
        request->requestAuthentication();
        return false;
    }
    return true;
}

// Gate for every endpoint that changes something. On top of checkAuth(), the
// request must not have been sent by another website — see core_http.h.
bool guardWrite(AsyncWebServerRequest* request) {
    const String& origin = request->header("Origin");
    const String& referer = request->header("Referer");
    if (!core::isTrustedOrigin(origin.c_str(), referer.c_str(), request->host().c_str())) {
        request->send(403, "application/json", "{\"ok\":false,\"msg\":\"Cross-site request refused\"}");
        return false;
    }
    return checkAuth(request);
}

// Read a text parameter, trimmed. False if it is missing, empty or too long.
bool boundedParam(AsyncWebServerRequest* request, const char* name, size_t maxLength, String& out) {
    if (!request->hasParam(name, true)) return false;
    out = request->getParam(name, true)->value();
    out.trim();
    return out.length() > 0 && out.length() <= maxLength;
}

// A latitude or longitude from a form field; NAN if it is absent or is not
// a number. (String::toFloat() would turn "" and "abc" into 0.0, which is a
// perfectly valid coordinate off the coast of Ghana.)
float formCoordinate(AsyncWebServerRequest* request, const char* name) {
    if (!request->hasParam(name, true)) return NAN;
    const String& text = request->getParam(name, true)->value();
    if (text.length() == 0) return NAN;
    char* end = nullptr;
    const float value = strtof(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0') return NAN;
    return value;
}

// ===== Web Server =====
void setupWebServer() {
    // Serve the configuration page
    server.on("/", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        // Served straight from flash — no heap copy per request
        request->send(200, "text/html", PORTAL_HTML_START, portalHtmlLength());
    });

    // Captive portal detection endpoints
    server.on("/generate_204", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        request->redirect(portalUrl());
    });
    server.on("/hotspot-detect.html", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        request->redirect(portalUrl());
    });
    server.on("/fwlink", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        request->redirect(portalUrl());
    });

    // API: Get current status
    server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        JsonDocument doc;
        doc["mode"] = (appMode == MODE_AP_SETUP) ? "setup" : "running";
        doc["wifi_connected"] = (WiFi.status() == WL_CONNECTED);
        doc["wifi_ssid"] = wifiSSID;
        doc["ip"] = WiFi.localIP().toString();
        doc["hostname"] = DEVICE_HOSTNAME ".local";
        doc["station_count"] = stationCount;
        doc["departure_count"] = departureCount;
        doc["uptime_seconds"] = millis() / 1000;
        doc["data_stale"] = (lastSuccessfulFetch > 0 && millis() - lastSuccessfulFetch > STALE_DATA_THRESHOLD);
        // "display_sleeping" is what older pages and scripts know: is it dark?
        doc["display_sleeping"] = power.isDark();
        doc["display_on"] = !power.isDark();
        doc["display_state"] = lightName(power.light());
        doc["test_picture"] = (testPictureSince != 0);
        doc["free_heap"] = ESP.getFreeHeap();
        // The largest piece of it: what /api/screen and a TLS connection need.
        doc["largest_free_block"] =
            heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        // Diagnostics
        doc["firmware"] = FW_VERSION;
        // Which hardware this is: decides which firmware file fits, and
        // which button the portal names for the factory reset.
        doc["board"] = boardId();
        doc["board_name"] = BOARD_NAME;
        doc["mac"] = WiFi.macAddress();  // tells one device from another
        doc["reset_button"] = RESET_BUTTON_NAME;
        doc["panel_driver"] = panel::driverName();
        doc["panel_started"] = panelStarted;
        if (!panelStarted) doc["panel_error"] = panel::startError();
        doc["time_valid"] = timeIsValid();
        doc["wifi_rssi"] = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;
        doc["reset_reason"] = (int)esp_reset_reason();
        doc["update_on_probation"] = updateOnProbation();
        doc["auth_enabled"] = authEnabled;
        // Lets the portal ask for a device password during first-time setup.
        doc["needs_admin_password"] = (authPassword.length() == 0);
        
        JsonArray stArr = doc["stations"].to<JsonArray>();
        for (int i = 0; i < stationCount; i++) {
            JsonObject st = stArr.add<JsonObject>();
            st["id"] = stations[i].id;
            st["name"] = stations[i].name;
            st["walk_time"] = stations[i].walkTime;
            // false: saved under another source, so the active one cannot
            // load it. The page offers to carry such stations over.
            st["native"] = transit::idFitsDialect(stations[i].id.c_str(), activeProvider->dialect);
            // true: the source no longer knows this ID (its dataset was
            // replaced) and the board is being fetched by position instead.
            st["stale"] = stations[i].idStale;
            // Which lines and destinations it shows, see transit::StationFilter
            st["lines"] = stations[i].filter.lines;
            st["hidden"] = stations[i].filter.hidden;
        }

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: Save WiFi credentials
    server.on("/api/wifi", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        String ssid;
        if (!boundedParam(request, "ssid", 32, ssid) || !request->hasParam("password", true)) {
            request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Missing ssid or password\"}");
            return;
        }
        String password = request->getParam("password", true)->value();
        if (password.length() > 64) {
            request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Password too long\"}");
            return;
        }

        // First-time setup happens on an open hotspot, and afterwards the
        // portal is reachable by everyone on the home network. Choosing a
        // device password is therefore part of setting it up. Only asked for
        // while none has ever been set.
        if (authPassword.length() == 0) {
            String admin = request->hasParam("admin_password", true)
                ? request->getParam("admin_password", true)->value() : String();
            if (admin.length() < AUTH_MIN_PASSWORD_LENGTH || admin.length() > AUTH_MAX_PASSWORD_LENGTH) {
                request->send(400, "application/json",
                    "{\"ok\":false,\"code\":\"need_admin_password\",\"msg\":\"Choose a device password of 8 to 64 characters\"}");
                return;
            }
            authPassword = admin;
            authEnabled = true;
        }

        wifiSSID = ssid;
        wifiPassword = password;
        saveSettings();
        request->send(200, "application/json", "{\"ok\":true,\"msg\":\"WiFi saved. Restarting...\"}");
        pendingRebootAt = millis() + REBOOT_DELAY;
    });

    // API: Scan WiFi networks.
    // Kicks off an asynchronous scan and reports "pending" until it finishes —
    // a synchronous scan would block the web server for several seconds.
    server.on("/api/wifi/scan", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        int n = WiFi.scanComplete();
        if (n == WIFI_SCAN_RUNNING) {
            request->send(200, "application/json", "{\"status\":\"pending\"}");
            return;
        }
        if (n == WIFI_SCAN_FAILED) {
            WiFi.scanNetworks(true);  // async
            request->send(200, "application/json", "{\"status\":\"pending\"}");
            return;
        }

        JsonDocument doc;
        doc["status"] = "done";
        JsonArray networks = doc["networks"].to<JsonArray>();
        for (int i = 0; i < n && i < 20; i++) {
            JsonObject net = networks.add<JsonObject>();
            net["ssid"] = WiFi.SSID(i);
            net["rssi"] = WiFi.RSSI(i);
            net["encrypted"] = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
        }
        WiFi.scanDelete();
        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: Search stations on the active source (proxied so the browser doesn't need CORS).
    // The actual HTTPS call happens in loop(); the client polls /api/job.
    server.on("/api/stations/search", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        if (!request->hasParam("q")) {
            request->send(400, "application/json", "{\"error\":\"Missing q param\"}");
            return;
        }
        if (WiFi.status() != WL_CONNECTED) {
            request->send(503, "application/json", "{\"error\":\"WiFi not connected\"}");
            return;
        }
        if (jobType != JOB_NONE) {
            request->send(429, "application/json", "{\"error\":\"Busy, try again\"}");
            return;
        }
        jobParam = request->getParam("q")->value();
        jobResult = "";
        jobHttpCode = 0;
        jobFinished = false;
        jobType = JOB_STATION_SEARCH;
        request->send(202, "application/json", "{\"status\":\"pending\"}");
    });

    // API: Which lines leave from a saved station, and where to? For the page
    // that lets the owner choose among them. Runs in loop(), polled via /api/job.
    server.on("/api/stations/lines", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        if (!request->hasParam("id")) {
            request->send(400, "application/json", "{\"error\":\"Missing id param\"}");
            return;
        }
        if (WiFi.status() != WL_CONNECTED) {
            request->send(503, "application/json", "{\"error\":\"WiFi not connected\"}");
            return;
        }
        if (jobType != JOB_NONE) {
            request->send(429, "application/json", "{\"error\":\"Busy, try again\"}");
            return;
        }
        jobParam = request->getParam("id")->value();
        jobResult = "";
        jobHttpCode = 0;
        jobFinished = false;
        jobType = JOB_STATION_LINES;
        request->send(202, "application/json", "{\"status\":\"pending\"}");
    });

    // API: Poll the result of the queued network job
    server.on("/api/job", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        if (jobFinished) {
            // The outcome of a station remap is applied here rather than in
            // loop(): every other change to the station list happens on this
            // task, so they cannot interleave.
            if (jobType == JOB_STATION_REMAP && jobHttpCode == 200) {
                jobResult = applyStationRemap();
            }
            String body = "{\"status\":\"done\",\"code\":" + String(jobHttpCode) + ",\"data\":" +
                          (jobResult.length() ? jobResult : "null") + "}";
            request->send(200, "application/json", body);
            // One-shot: clear so the next request can queue work. jobType is
            // reset first — otherwise processPendingJob() could observe
            // "queued but not finished" and run the job all over again.
            jobType = JOB_NONE;
            jobFinished = false;
            jobResult = "";
        } else if (jobType != JOB_NONE) {
            request->send(200, "application/json", "{\"status\":\"pending\"}");
        } else {
            request->send(404, "application/json", "{\"status\":\"none\"}");
        }
    });

    // API: Add station
    // Matched exactly. A plain "/api/stations" also claims every path below
    // it, and being registered first it answered the POSTs meant for
    // /api/stations/remove, /walktime and /remap with "Missing id or name".
    server.on(AsyncURIMatcher::exact("/api/stations"), HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        if (request->hasParam("id", true) && request->hasParam("name", true)) {
            if (stationCount >= MAX_STATIONS) {
                request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Max stations reached\"}");
                return;
            }
            String id, name;
            if (!boundedParam(request, "id", MAX_STATION_ID_LENGTH, id) ||
                !boundedParam(request, "name", MAX_STATION_NAME_LENGTH, name)) {
                request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid id or name\"}");
                return;
            }
            // A search result of another source (the source was changed
            // while the list was on screen) would be saved and never shown.
            if (!transit::idFitsDialect(id.c_str(), activeProvider->dialect)) {
                request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Wrong source\"}");
                return;
            }
            // Check for duplicate
            for (int i = 0; i < stationCount; i++) {
                if (stations[i].id == id) {
                    request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Already added\"}");
                    return;
                }
            }
            stations[stationCount].id = id;
            stations[stationCount].name = name;
            stations[stationCount].walkTime = 0;
            if (request->hasParam("walk_time", true)) {
                stations[stationCount].walkTime =
                    constrain((int)request->getParam("walk_time", true)->value().toInt(), 0, MAX_WALK_TIME);
            }
            // The search result's position, when the page sends it. Both or
            // neither: half a coordinate is no position.
            float lat = formCoordinate(request, "lat");
            float lon = formCoordinate(request, "lon");
            if (!transit::hasPosition(lat, lon)) lat = lon = NAN;
            stations[stationCount].lat = lat;
            stations[stationCount].lon = lon;
            stations[stationCount].idStale = false;
            stations[stationCount].filter = transit::StationFilter();
            stationCount++;
            saveSettings();
            lastFetchTime = 0; // Trigger immediate refresh
            request->send(200, "application/json", "{\"ok\":true}");
        } else {
            request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Missing id or name\"}");
        }
    });

    // API: Remove station
    server.on("/api/stations/remove", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        if (request->hasParam("id", true)) {
            String id = request->getParam("id", true)->value();
            int found = -1;
            for (int i = 0; i < stationCount; i++) {
                if (stations[i].id == id) { found = i; break; }
            }
            if (found >= 0) {
                for (int i = found; i < stationCount - 1; i++) {
                    stations[i] = stations[i + 1];
                }
                stationCount--;
                if (activeStationIdx >= stationCount) activeStationIdx = 0;
                saveSettings();
                lastFetchTime = 0; // its departures leave the board with the next round
                request->send(200, "application/json", "{\"ok\":true}");
            } else {
                request->send(404, "application/json", "{\"ok\":false,\"msg\":\"Not found\"}");
            }
        } else {
            request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Missing id\"}");
        }
    });

    // API: Update station walk time
    server.on("/api/stations/walktime", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        if (request->hasParam("id", true) && request->hasParam("walk_time", true)) {
            String id = request->getParam("id", true)->value();
            int wt = request->getParam("walk_time", true)->value().toInt();
            wt = constrain(wt, 0, MAX_WALK_TIME);
            for (int i = 0; i < stationCount; i++) {
                if (stations[i].id == id) {
                    stations[i].walkTime = wt;
                    saveSettings();
                    lastFetchTime = 0; // Trigger refresh
                    request->send(200, "application/json", "{\"ok\":true}");
                    return;
                }
            }
            request->send(404, "application/json", "{\"ok\":false,\"msg\":\"Station not found\"}");
        } else {
            request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Missing id or walk_time\"}");
        }
    });

    // API: Choose which lines and destinations a station shows. Both texts
    // are described at transit::StationFilter; empty means all.
    server.on("/api/stations/filter", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        if (!request->hasParam("id", true) || !request->hasParam("lines", true) ||
            !request->hasParam("hidden", true)) {
            request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Missing id, lines or hidden\"}");
            return;
        }
        const String& id = request->getParam("id", true)->value();
        const String& lines = request->getParam("lines", true)->value();
        const String& hidden = request->getParam("hidden", true)->value();
        if (!transit::isValidStationFilter(lines.c_str(), hidden.c_str())) {
            request->send(400, "application/json", "{\"ok\":false,\"code\":\"bad_filter\",\"msg\":\"Too many or malformed entries\"}");
            return;
        }
        for (int i = 0; i < stationCount; i++) {
            if (stations[i].id != id) continue;
            stations[i].filter.lines = lines.c_str();
            stations[i].filter.hidden = hidden.c_str();
            saveSettings();
            lastFetchTime = 0; // Trigger refresh
            request->send(200, "application/json", "{\"ok\":true}");
            return;
        }
        request->send(404, "application/json", "{\"ok\":false,\"msg\":\"Station not found\"}");
    });

    // API: Carry the saved stations over to the active source.
    // Station IDs belong to the source they came from, so after a change of
    // source the saved ones resolve to nothing. This looks each of them up
    // again by name — confirmed by position where one is on record — and
    // gives it the new source's ID. A station without a counterpart is kept
    // as it is; nothing is ever dropped. Runs in loop(), polled via /api/job.
    server.on("/api/stations/remap", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        if (WiFi.status() != WL_CONNECTED) {
            request->send(503, "application/json", "{\"error\":\"WiFi not connected\"}");
            return;
        }
        if (jobType != JOB_NONE) {
            request->send(429, "application/json", "{\"error\":\"Busy, try again\"}");
            return;
        }
        jobParam = "";
        jobResult = "";
        jobHttpCode = 0;
        jobFinished = false;
        jobType = JOB_STATION_REMAP;
        request->send(202, "application/json", "{\"status\":\"pending\"}");
    });

    // Settings GET
    server.on("/api/settings", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        JsonDocument doc;
        doc["dep_count"] = depCountSetting;
        doc["scroll_enabled"] = scrollEnabled;
        doc["scroll_speed"] = scrollSpeedSetting;
        doc["sleep_enabled"] = sleepEnabled;
        // "sleep_days" is the whole plan (core_power.h); the two hours are
        // Monday's, for whoever knows only one night for every day.
        doc["sleep_start"] = nightPlan.days[1].start;
        doc["sleep_end"] = nightPlan.days[1].end;
        char nights[core::kNightPlanTextBytes];
        core::formatNightPlan(nightPlan, nights);
        doc["sleep_days"] = nights;
        doc["night_dim"] = nightDim;
        doc["night_brightness"] = nightBrightness;
        doc["display_on"] = !power.isDark();
        doc["display_state"] = lightName(power.light());
        doc["rotate_180"] = (bool)rotateDisplay;
        doc["brightness"] = brightnessSetting;
        doc["brightness_max"] = MAX_BRIGHTNESS;
        doc["api_host"] = apiHost;
        // The sources this firmware can ask, so the page lists exactly those.
        JsonArray providerList = doc["providers"].to<JsonArray>();
        for (size_t i = 0; i < transit::providerCount(); i++) {
            const transit::Provider& provider = transit::providerAt(i);
            JsonObject entry = providerList.add<JsonObject>();
            entry["host"] = provider.host;
            entry["label"] = provider.label;
            if (provider.attributionText && provider.attributionUrl) {
                entry["attribution"] = provider.attributionText;
                entry["attribution_url"] = provider.attributionUrl;
            }
            if (provider.note) entry["note"] = provider.note;
        }
        doc["filter_suburban"] = filters.suburban;
        doc["filter_subway"] = filters.subway;
        doc["filter_tram"] = filters.tram;
        doc["filter_bus"] = filters.bus;
        doc["filter_ferry"] = filters.ferry;
        doc["filter_express"] = filters.express;
        doc["filter_regional"] = filters.regional;
        doc["style"] = display::styleId(displaySettings.style);
        doc["theme"] = display::themeId(displaySettings.theme);
        char ledColor[8];
        display::formatHexColor(displaySettings.customColor, ledColor);
        doc["led_color"] = ledColor;
        doc["blink_arriving"] = displaySettings.blinkArriving;
        // What there is to choose from, for Home Assistant and scripts.
        JsonArray styles = doc["styles"].to<JsonArray>();
        for (int i = 0; i < display::kStyleCount; i++) styles.add(display::styleId((display::Style)i));
        JsonArray themes = doc["themes"].to<JsonArray>();
        for (int i = 0; i < display::kThemeCount; i++) themes.add(display::themeId((display::Theme)i));
        doc["auth_enabled"] = authEnabled;
        // Never echo the password back, even to an already-authenticated caller.
        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // Settings POST
    server.on("/api/settings", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        bool changed = false;
        bool switched = false;  // the display, by hand: nothing to store

        // Design. Checked before anything is applied, so a request with a
        // value this firmware does not know changes nothing at all.
        display::Settings design = displaySettings;
        bool designChanged = false;
        if (request->hasParam("style", true)) {
            if (!display::styleFromId(request->getParam("style", true)->value().c_str(), &design.style)) {
                request->send(400, "application/json", "{\"ok\":false,\"code\":\"unknown_style\",\"msg\":\"Unknown style\"}");
                return;
            }
            designChanged = true;
        }
        if (request->hasParam("theme", true)) {
            if (!display::themeFromId(request->getParam("theme", true)->value().c_str(), &design.theme)) {
                request->send(400, "application/json", "{\"ok\":false,\"code\":\"unknown_theme\",\"msg\":\"Unknown theme\"}");
                return;
            }
            designChanged = true;
        }
        if (request->hasParam("led_color", true)) {
            uint32_t color = 0;
            if (!display::parseHexColor(request->getParam("led_color", true)->value().c_str(), &color)) {
                request->send(400, "application/json", "{\"ok\":false,\"code\":\"bad_color\",\"msg\":\"Colour must look like #rrggbb\"}");
                return;
            }
            // A colour the LEDs can hardly show would look like a display
            // that is switched off.
            if (!display::isUsableLedColor(color)) {
                request->send(400, "application/json", "{\"ok\":false,\"code\":\"color_too_dark\",\"msg\":\"Colour is too dark for the display\"}");
                return;
            }
            design.customColor = color;
            designChanged = true;
        }
        if (request->hasParam("blink_arriving", true)) {
            design.blinkArriving = request->getParam("blink_arriving", true)->value() == "1";
            designChanged = true;
        }

        if (request->hasParam("dep_count", true)) {
            int val = request->getParam("dep_count", true)->value().toInt();
            if (val >= 1 && val <= 15) {
                if (val != depCountSetting) lastFetchTime = 0; // fetch for the new row count
                depCountSetting = val;
                changed = true;
            }
        }
        if (request->hasParam("scroll_enabled", true)) {
            scrollEnabled = request->getParam("scroll_enabled", true)->value() == "1";
            changed = true;
        }
        if (request->hasParam("scroll_speed", true)) {
            int val = request->getParam("scroll_speed", true)->value().toInt();
            if (val >= 1000 && val <= 10000) {
                scrollSpeedSetting = val;
                changed = true;
            }
        }
        if (request->hasParam("sleep_enabled", true)) {
            sleepEnabled = request->getParam("sleep_enabled", true)->value() == "1";
            changed = true;
        }
        // One pair of hours for every day of the week...
        if (request->hasParam("sleep_start", true)) {
            int val = request->getParam("sleep_start", true)->value().toInt();
            if (val >= 0 && val <= 23) {
                for (core::Night& night : nightPlan.days) { night.start = val; night.on = true; }
                changed = true;
            }
        }
        if (request->hasParam("sleep_end", true)) {
            int val = request->getParam("sleep_end", true)->value().toInt();
            if (val >= 0 && val <= 23) {
                for (core::Night& night : nightPlan.days) { night.end = val; night.on = true; }
                changed = true;
            }
        }
        // ...or the whole plan, one night per day.
        if (request->hasParam("sleep_days", true)) {
            if (core::parseNightPlan(request->getParam("sleep_days", true)->value().c_str(), &nightPlan)) {
                changed = true;
            }
        }
        if (request->hasParam("night_dim", true)) {
            nightDim = request->getParam("night_dim", true)->value() == "1";
            brightnessDirty = true;
            changed = true;
        }
        if (request->hasParam("night_brightness", true)) {
            int val = request->getParam("night_brightness", true)->value().toInt();
            if (val >= MIN_BRIGHTNESS && val <= 255) {
                nightBrightness = min(val, MAX_BRIGHTNESS);
                brightnessDirty = true;
                changed = true;
            }
        }
        if (request->hasParam("rotate_180", true)) {
            rotateDisplay = request->getParam("rotate_180", true)->value() == "1";
            changed = true;
        }
        if (request->hasParam("display_on", true)) {
            power.set(request->getParam("display_on", true)->value() == "1");
            switched = true;
        }
        if (request->hasParam("brightness", true)) {
            int val = request->getParam("brightness", true)->value().toInt();
            if (val >= MIN_BRIGHTNESS && val <= 255) {
                // Values above the limit (an older portal page, a script) are
                // capped rather than refused.
                brightnessSetting = min(val, MAX_BRIGHTNESS);
                brightnessDirty = true;  // loop() applies it
                changed = true;
            }
        }
        if (request->hasParam("api_host", true)) {
            String val = request->getParam("api_host", true)->value();
            // Only hosts from the provider table: the device never contacts
            // an address a request handed it.
            if (transit::findProvider(val.c_str()) != nullptr) {
                selectProvider(val);
                lastFetchTime = 0; // Trigger immediate re-fetch
                changed = true;
            }
        }
        // Transport filters — each is optional and independent, same as the
        // web app's checkboxes. Any of them changing should refetch.
        struct { const char* param; bool* field; } filterParams[] = {
            { "filter_suburban", &filters.suburban },
            { "filter_subway",   &filters.subway   },
            { "filter_tram",     &filters.tram     },
            { "filter_bus",      &filters.bus      },
            { "filter_ferry",    &filters.ferry    },
            { "filter_express",  &filters.express  },
            { "filter_regional", &filters.regional }
        };
        for (auto& f : filterParams) {
            if (request->hasParam(f.param, true)) {
                *f.field = request->getParam(f.param, true)->value() == "1";
                lastFetchTime = 0;
                changed = true;
            }
        }
        // Security: a blank auth_password is ignored rather than clearing the
        // stored one — there is no way to "empty" it, only replace it. Handled
        // before auth_enabled below so submitting both together (typical portal
        // flow: type a password, tick "enabled", save) enables in one request.
        if (request->hasParam("auth_password", true)) {
            String val = request->getParam("auth_password", true)->value();
            if (val.length() > 0) {
                if (val.length() < AUTH_MIN_PASSWORD_LENGTH || val.length() > AUTH_MAX_PASSWORD_LENGTH) {
                    request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Password must be 8 to 64 characters\"}");
                    return;
                }
                authPassword = val;
                changed = true;
            }
        }
        if (request->hasParam("auth_enabled", true)) {
            bool wantEnabled = request->getParam("auth_enabled", true)->value() == "1";
            if (!wantEnabled) {
                authEnabled = false;
                changed = true;
            } else if (authPassword.length() > 0) {
                authEnabled = true;
                changed = true;
            } else {
                request->send(400, "application/json", "{\"ok\":false,\"msg\":\"Set a password before enabling\"}");
                return;
            }
        }
        if (designChanged) {
            displaySettings = design;  // shown with the next frame, no restart
            changed = true;
        }
        if (changed) saveSettings();
        if (changed || switched) {
            request->send(200, "application/json", "{\"ok\":true}");
        } else {
            request->send(400, "application/json", "{\"ok\":false,\"msg\":\"No valid params\"}");
        }
    });

    // API: Show the test picture for a while (on=0: stop it).
    server.on("/api/display/test", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        const bool on = !request->hasParam("on", true) || request->getParam("on", true)->value() == "1";
        const unsigned long now = millis();
        testPictureSince = !on ? 0 : now != 0 ? now : 1;
        request->send(200, "application/json", "{\"ok\":true}");
    });

    // API: What the display shows right now, for the portal's live preview.
    // 128 x 32 pixels, row by row from the top left, two bytes per pixel
    // (RGB565, low byte first): 8192 bytes.
    server.on("/api/screen", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        // The response is sent in pieces after this handler has returned, so
        // it gets its own copy: one complete picture, never half of the next.
        // The preview is a convenience and must never cost the device its
        // memory: when it is short, the answer is "not now". (The largest
        // block is asked of the heap that malloc() uses; ESP.getMaxAllocHeap()
        // also counts memory that cannot hold data.)
        uint8_t* copy = nullptr;
        if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= SCREEN_MIN_FREE_BLOCK) {
            copy = (uint8_t*)malloc(display::Frame::kBytes);
        }
        if (copy == nullptr) {
            request->send(503, "application/json", "{\"error\":\"busy\"}");
            return;
        }
        xSemaphoreTake(frameLock, portMAX_DELAY);
        memcpy(copy, shownFrame.data(), display::Frame::kBytes);
        xSemaphoreGive(frameLock);

        // Freed when the response is, whether it was sent in full or not.
        std::shared_ptr<uint8_t> picture(copy, free);
        AsyncWebServerResponse* response = request->beginResponse(
            "application/octet-stream", display::Frame::kBytes,
            [picture](uint8_t* buffer, size_t maxLen, size_t index) -> size_t {
                if (index >= display::Frame::kBytes) return 0;
                const size_t n = min(maxLen, (size_t)display::Frame::kBytes - index);
                memcpy(buffer, picture.get() + index, n);
                return n;
            });
        response->addHeader("Cache-Control", "no-store");
        request->send(response);
    });

    // API: Factory reset
    server.on("/api/factory-reset", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        request->send(200, "application/json", "{\"ok\":true,\"msg\":\"Factory reset. Rebooting...\"}");
        pendingFactoryReset = true;
        pendingRebootAt = millis() + REBOOT_DELAY;
    });

    // API: Check for firmware update (GitHub releases).
    // Queued like the station search — the client polls /api/job for the result.
    server.on("/api/firmware/check", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        if (WiFi.status() != WL_CONNECTED) {
            request->send(503, "application/json", "{\"error\":\"WiFi not connected\"}");
            return;
        }
        if (jobType != JOB_NONE) {
            request->send(429, "application/json", "{\"error\":\"Busy, try again\"}");
            return;
        }
        jobResult = "";
        jobHttpCode = 0;
        jobFinished = false;
        jobType = JOB_FIRMWARE_CHECK;
        request->send(202, "application/json", "{\"status\":\"pending\"}");
    });

    // API: Install the latest release.
    // Takes no parameters: where updates come from is fixed in the firmware
    // (config.h), never supplied by the caller. Runs in loop(); progress is
    // reported by /api/firmware/status.
    server.on("/api/firmware/update", HTTP_POST, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!guardWrite(request)) return;
        if (WiFi.status() != WL_CONNECTED) {
            request->send(503, "application/json", "{\"ok\":false,\"error\":\"no_wifi\"}");
            return;
        }
        if (jobType != JOB_NONE) {
            request->send(429, "application/json", "{\"ok\":false,\"error\":\"busy\"}");
            return;
        }
        fwError = "";
        fwProgress = 0;
        fwState = FW_CHECKING;
        jobType = JOB_FIRMWARE_UPDATE;
        request->send(202, "application/json", "{\"ok\":true}");
    });

    // API: Progress of the online update
    server.on("/api/firmware/status", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        static const char* const names[] = {"idle", "checking", "downloading", "verifying", "installed", "failed"};
        String body = "{\"state\":\"" + String(names[fwState]) + "\",\"progress\":" + String(fwProgress) +
                      ",\"error\":\"" + String(fwError) + "\",\"signature_required\":" +
                      (fwverify::signatureRequired(UPDATE_PUBLIC_KEY_PEM) ? "true" : "false") + "}";
        request->send(200, "application/json", body);
    });

    // API: Manual firmware upload.
    // Multipart form with the firmware file and, where the device requires
    // signed updates, the matching ".sig" file sent *before* it.
    server.on("/api/firmware/upload", HTTP_POST,
        // Response handler (called after upload completes)
        [](AsyncWebServerRequest* request) {
            StateGuard state;
            if (request != uploadOwner) {
                // Not the request the upload state belongs to: it carried no
                // file at all, or it arrived while another upload was under
                // way and was turned away. Nothing has been checked yet.
                if (!guardWrite(request)) return;
                if (request->hasAttribute(UPLOAD_TURNED_AWAY)) {
                    request->send(409, "application/json", "{\"ok\":false,\"error\":\"busy\"}");
                } else {
                    request->send(400, "application/json", "{\"ok\":false,\"error\":\"no_file\"}");
                }
                return;
            }
            uploadOwner = nullptr;
            // If the request was refused, the upload handler below already
            // answered via guardWrite() — a second response to the same
            // request is unsafe, so just stop here.
            if (!otaUploadAuthorized) return;
            if (uploadError != nullptr) {
                request->send(400, "application/json", "{\"ok\":false,\"error\":\"" + String(uploadError) + "\"}");
            } else if (Update.hasError()) {
                request->send(500, "application/json", "{\"ok\":false,\"error\":\"flash_failed\"}");
            } else {
                request->send(200, "application/json", "{\"ok\":true}");
                // Restart from loop(), after the response has been flushed —
                // never delay() or restart inside the network task.
                pendingRebootAt = millis() + REBOOT_DELAY;
            }
        },
        // Upload handler (called for each chunk of each file)
        [](AsyncWebServerRequest* request, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
            if (request != uploadOwner) {
                // A request that arrives while another one's upload is under
                // way is turned away for good: its files are dropped and its
                // response says "busy". It must never continue, answer for
                // or abort an upload that passed someone else's password
                // check.
                if (request->hasAttribute(UPLOAD_TURNED_AWAY)) return;
                if (uploadOwner != nullptr) {
                    request->setAttribute(UPLOAD_TURNED_AWAY, true);
                    return;
                }
                // First chunk of this request. Checked once per upload,
                // before a single byte is written to flash.
                uploadOwner = request;
                uploadError = nullptr;
                uploadSignatureLength = 0;
                uploadWriting = false;
                otaUploadAuthorized = guardWrite(request);
                // A connection that drops half-way must not leave a
                // half-written update or a stale "in progress" behind.
                request->onDisconnect([request]() {
                    if (request != uploadOwner) return;  // answered: nothing left to clean up
                    uploadOwner = nullptr;
                    abandonUploadedImage();
                });
            }
            if (!otaUploadAuthorized || uploadError != nullptr) return;

            if (filename.endsWith(".sig")) {
                if (index + len > sizeof(uploadSignature)) {
                    uploadError = "bad_signature";
                    return;
                }
                memcpy(uploadSignature + index, data, len);
                uploadSignatureLength = index + len;
                return;
            }

            const size_t fileBytes = index + len;  // of the image, up to and including this chunk
            if (index == 0) {
                Serial.printf("[OTA] Upload start: %s\n", filename.c_str());
                // A second image in the same request starts over.
                abandonUploadedImage();
                uploadHead.reset();
            }
            if (!uploadWriting) {
                // Nothing is written until the beginning of the image has
                // shown that it is this firmware, built for this board.
                const size_t taken = uploadHead.feed(data, len);
                data += taken;
                len -= taken;
                if (!uploadHead.complete()) {
                    if (final) uploadError = "not_firmware";  // too short to be an image
                    return;
                }
                const core::ImageVerdict verdict = core::checkImageHead(
                    uploadHead.bytes, uploadHead.length, CONFIG_IDF_FIRMWARE_CHIP_ID, boardId());
                if (verdict != core::IMAGE_OK) {
                    char imageBoard[sizeof(core::BoardMarker::board)];
                    core::imageBoardId(uploadHead.bytes, uploadHead.length, imageBoard, sizeof(imageBoard));
                    Serial.printf("[OTA] Upload refused: %s (image is for board '%s', this is '%s')\n",
                                  verdict == core::IMAGE_WRONG_BOARD ? "wrong board" : "not a firmware image",
                                  imageBoard, boardId());
                    uploadError = verdict == core::IMAGE_WRONG_BOARD ? "wrong_board" : "not_firmware";
                    return;
                }
                if (Update.isRunning()) {
                    uploadError = "busy";  // an online update is being installed
                    return;
                }
                if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
                    Serial.printf("[OTA] Begin failed: %s\n", Update.errorString());
                    uploadError = "flash_failed";
                    return;
                }
                uploadWriting = true;
                mbedtls_sha256_init(&uploadSha);
                mbedtls_sha256_starts_ret(&uploadSha, 0);
                mbedtls_sha256_update_ret(&uploadSha, uploadHead.bytes, uploadHead.length);
                if (Update.write(uploadHead.bytes, uploadHead.length) != uploadHead.length) {
                    Serial.printf("[OTA] Write failed: %s\n", Update.errorString());
                    abandonUploadedImage();
                    uploadError = "flash_failed";
                    return;
                }
            }
            if (len > 0) {
                mbedtls_sha256_update_ret(&uploadSha, data, len);
                if (Update.write(data, len) != len) {
                    Serial.printf("[OTA] Write failed: %s\n", Update.errorString());
                    abandonUploadedImage();
                    uploadError = "flash_failed";
                    return;
                }
            }
            if (final) {
                uint8_t digest[32];
                mbedtls_sha256_finish_ret(&uploadSha, digest);
                mbedtls_sha256_free(&uploadSha);
                // The new firmware only becomes the one to boot in
                // Update.end(); refusing here leaves the running one in place.
                if (fwverify::signatureRequired(UPDATE_PUBLIC_KEY_PEM) &&
                    !fwverify::verifyDigest(UPDATE_PUBLIC_KEY_PEM, digest, uploadSignature, uploadSignatureLength)) {
                    Serial.println("[OTA] Upload refused: signature missing or wrong");
                    abandonUploadedImage();
                    uploadError = uploadSignatureLength == 0 ? "signature_missing" : "bad_signature";
                    return;
                }
                if (Update.end(true)) {
                    Serial.printf("[OTA] Upload complete: %u bytes\n", (unsigned)fileBytes);
                } else {
                    Serial.printf("[OTA] Upload end failed: %s\n", Update.errorString());
                }
                uploadWriting = false;  // either way the update is no longer running
            }
        }
    );

    // API: Get firmware version
    server.on("/api/firmware/version", HTTP_GET, [](AsyncWebServerRequest* request) {
        StateGuard state;
        if (!checkAuth(request)) return;
        // The board is part of the answer because it decides which release
        // file fits this device: abfahrtsmonitor-<board>.bin.
        request->send(200, "application/json",
                      "{\"version\":\"" + String(FW_VERSION) + "\",\"board\":\"" + String(boardId()) +
                      "\",\"board_name\":\"" BOARD_NAME "\",\"file\":\"" FW_ASSET_NAME "\"}");
    });

    // Catch-all for captive portal
    server.onNotFound([](AsyncWebServerRequest* request) {
        request->redirect(portalUrl());
    });

    server.begin();
    Serial.println("Web server started");
}

// ===== Deferred Network Jobs =====
// Run from loop() so the AsyncTCP task is never blocked by a TLS handshake.
void processPendingJob() {
    if (jobType == JOB_NONE) return;

    if (jobFinished) {
        // Nobody collected the result (page closed mid-request) — drop it so
        // the next search isn't rejected as "busy" forever.
        if (millis() - jobFinishedAt > JOB_RESULT_TTL) {
            jobType = JOB_NONE;
            jobFinished = false;
            jobResult = "";
            // An uncollected remap is simply not applied: the stations stay
            // as they were and the page offers the remap again.
            remapProposalCount = 0;
        }
        return;
    }

    // The display is not redrawn while the request below is under way.
    showSteadyFrame();

    switch (jobType) {
        case JOB_STATION_SEARCH: runStationSearch(); break;
        case JOB_STATION_LINES: runStationLines(); break;
        case JOB_STATION_REMAP: runStationRemap(); break;
        case JOB_FIRMWARE_CHECK: runFirmwareCheck(); break;
        case JOB_FIRMWARE_UPDATE:
            // Reports through /api/firmware/status, not through /api/job.
            runFirmwareUpdate();
            jobType = JOB_NONE;
            return;
        default: break;
    }
    jobFinishedAt = millis();
    jobFinished = true;
}

// ===== Departure sources =====

// Point the device at the source stored under `host`. A host this firmware
// has no entry for (a setting written by another version) falls back to the
// default instead of being contacted.
void selectProvider(const String& host) {
    const transit::Provider* found = transit::findProvider(host.c_str());
    if (!found) found = transit::findProvider(TRANSIT_DEFAULT_HOST);
    if (!found) found = &transit::defaultProvider();
    activeProvider = found;
    apiHost = found->host;
}

// transitGet() result when the service answered 200 but the body could not
// be read. Clear of the range HTTPClient uses for its own errors (-1..-11).
#define TRANSIT_BAD_BODY (-100)

// One GET against a departure service. On a 200 the body is handed to
// `readBody` as a stream; nothing is buffered, the answers are larger than
// the free heap. Returns the HTTP status, a negative HTTPClient error, or
// TRANSIT_BAD_BODY.
int transitGet(const std::string& url, uint16_t timeoutMs, const std::function<bool(Stream&)>& readBody) {
    // Seconds of waiting: let the request handlers work meanwhile. `readBody`
    // therefore runs without the lock and must only write what belongs to
    // loop() alone (its own buffers, the result of the job it is running).
    StateRelease release;
    WiFiClientSecure client;  // declared first: it has to outlive `http`
#if TRANSIT_VERIFY_TLS
    // The server has to prove it is the service that was asked, against the
    // root certificates that ship with the Arduino core — the same check the
    // firmware update makes. Without it anyone on the network path could
    // hand the board a timetable of their own.
    client.setCACertBundle(CA_BUNDLE_START);
#else
    client.setInsecure();
#endif

    HTTPClient http;
    if (!http.begin(client, url.c_str())) return HTTPC_ERROR_CONNECTION_REFUSED;

    // HTTP/1.0 on purpose. Asked in 1.1, a MOTIS server answers with chunked
    // transfer encoding, and getStream() hands out the raw socket — chunk
    // sizes included — which is not JSON. A 1.0 request gets the plain body,
    // ended by the connection closing. transport.rest sends a Content-Length
    // either way; asking everyone in 1.0 keeps it to one way of reading.
    http.useHTTP10(true);
    http.setReuse(false);
    // None of the endpoints redirects; an answer that does is not followed
    // to a host that is not in the provider table.
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    // Who is asking: name, version and where to reach the maintainers.
    // Transitous requires it of every client (https://transitous.org/api/).
    http.setUserAgent(TRANSIT_USER_AGENT);
    http.setConnectTimeout(timeoutMs);
    http.setTimeout(timeoutMs);
    // The TLS handshake has a limit of its own, two minutes by default —
    // longer than the watchdog allows the loop to stand still. In seconds.
    client.setHandshakeTimeout((timeoutMs + 999) / 1000);

    int code = http.GET();
    if (code == HTTP_CODE_OK) {
        if (!readBody(http.getStream())) code = TRANSIT_BAD_BODY;
    } else if (code < 0) {
        // Say why: "connection refused" is also what a failed certificate
        // check looks like from up here.
        char reason[96] = "";
        client.lastError(reason, sizeof(reason));
        Serial.printf("[Transit] request failed: %s (%s)\n", http.errorToString(code).c_str(), reason);
    }
    http.end();
    return code;
}

#define STATION_SEARCH_RESULTS 8

void runStationSearch() {
    jobResult = "null";
    if (WiFi.status() != WL_CONNECTED) {
        jobHttpCode = 503;
        return;
    }

    const transit::Provider& provider = *activeProvider;
    const std::string url =
        transit::stationSearchUrl(provider, jobParam.c_str(), STATION_SEARCH_RESULTS, NAN, NAN);

    int code = transitGet(url, 8000, [&provider](Stream& body) {
        // Keep only the fields the page needs — the raw answer carries a lot
        // of geo/product data that would waste both heap and bandwidth.
        JsonDocument raw;
        if (transit::readStationSearch(provider.dialect, body, raw)) return false;

        // Both sources' answers leave here in one shape, so the page does not
        // have to know which one it is talking to.
        JsonDocument hits;
        transit::normalizeStations(provider.dialect, raw, hits, STATION_SEARCH_RESULTS);
        jobResult = "";
        serializeJson(hits, jobResult);
        return true;
    });

    if (code == TRANSIT_BAD_BODY) code = 500;       // answered, but not with what was asked for
    else if (code < 0) code = 502;                  // never reached the service
    jobHttpCode = code;
    if (code != 200) jobResult = "null";
}

// Look up, on the active source, every saved station that it cannot load:
// one saved under another source, or one whose ID it has stopped recognising.
// Only proposes; applyStationRemap() makes the changes.
void runStationRemap() {
    jobResult = "null";
    remapProposalCount = 0;
    if (WiFi.status() != WL_CONNECTED) {
        jobHttpCode = 503;
        return;
    }

    const transit::Provider& provider = *activeProvider;
    remapProvider = &provider;

    // The requests take seconds; work from a copy of what was saved.
    struct Saved { String id; String name; float lat; float lon; };
    Saved saved[MAX_STATIONS];
    int savedCount = 0;
    for (int i = 0; i < stationCount && i < MAX_STATIONS; i++) {
        const bool atHome = transit::idFitsDialect(stations[i].id.c_str(), provider.dialect) &&
                            !stations[i].idStale;
        if (atHome) continue;
        saved[savedCount++] = {stations[i].id, stations[i].name, stations[i].lat, stations[i].lon};
    }

    bool rateLimited = false;
    for (int i = 0; i < savedCount; i++) {
        RemapProposal& proposal = remapProposals[remapProposalCount++];
        proposal = RemapProposal();
        proposal.fromId = saved[i].id;
        if (rateLimited) continue;  // stays FAILED: reported, and nothing is changed
        if (i > 0) idle(200);

        const float lat = saved[i].lat;
        const float lon = saved[i].lon;
        const std::string url = transit::stationSearchUrl(provider, saved[i].name.c_str(),
                                                          STATION_SEARCH_RESULTS, lat, lon);
        int code = transitGet(url, 8000, [&](Stream& body) {
            JsonDocument raw;
            if (transit::readStationSearch(provider.dialect, body, raw)) return false;
            JsonDocument hits;
            transit::normalizeStations(provider.dialect, raw, hits, STATION_SEARCH_RESULTS);

            // The search ranks by name; where a position is on record it has
            // to confirm the hit. "Hauptbahnhof" exists in every city, and a
            // board for the wrong one is worse than none.
            const int pick = transit::pickCounterpart(hits.as<JsonArrayConst>(), lat, lon);
            if (pick < 0) {
                proposal.outcome = RemapProposal::UNMATCHED;
                return true;
            }
            JsonObjectConst hit = hits[pick];
            proposal.id = hit["id"] | "";
            proposal.name = hit["name"] | "";
            proposal.lat = hit["lat"] | (float)NAN;
            proposal.lon = hit["lon"] | (float)NAN;
            proposal.outcome = RemapProposal::MATCHED;
            return true;
        });
        esp_task_wdt_reset();

        if (code == 429) rateLimited = true;
        Serial.printf("[Remap] %s: HTTP %d, %s\n", saved[i].name.c_str(), code,
                      proposal.outcome == RemapProposal::MATCHED ? proposal.name.c_str()
                      : proposal.outcome == RemapProposal::UNMATCHED ? "no counterpart" : "failed");
    }

    jobHttpCode = 200;
}

// Apply what runStationRemap() found and report it. Called from the /api/job
// handler, i.e. on the web server's task like every other station change.
//
// A station is only ever rewritten in place — to the counterpart that was
// found for it. One without a counterpart, or whose lookup failed, is left
// exactly as it was: still saved, flagged in the page, and picked up again
// when the old source is selected.
String applyStationRemap() {
    JsonDocument doc;
    JsonArray matched = doc["matched"].to<JsonArray>();
    JsonArray unmatched = doc["unmatched"].to<JsonArray>();
    JsonArray failed = doc["failed"].to<JsonArray>();

    // The source was changed again while the lookups ran: these answers are
    // for the wrong one.
    const bool current = (remapProvider == activeProvider);
    bool changed = false;

    for (int i = 0; i < remapProposalCount; i++) {
        const RemapProposal& proposal = remapProposals[i];
        int idx = -1;
        for (int j = 0; j < stationCount; j++) {
            if (stations[j].id == proposal.fromId) { idx = j; break; }
        }
        if (idx < 0) continue;  // removed in the meantime
        Station& station = stations[idx];

        if (!current) {
            // Looked up for a source that is no longer selected. Only worth
            // a word if the station is foreign to the one that is now.
            if (!transit::idFitsDialect(station.id.c_str(), activeProvider->dialect) || station.idStale) {
                failed.add(station.name);
            }
            continue;
        }
        if (proposal.outcome == RemapProposal::FAILED) {
            failed.add(station.name);
            continue;
        }
        if (proposal.outcome == RemapProposal::UNMATCHED || proposal.id.length() == 0) {
            unmatched.add(station.name);
            continue;
        }
        // Two saved stations can turn out to be the same stop on this source.
        bool taken = false;
        for (int j = 0; j < stationCount; j++) {
            if (j != idx && stations[j].id == proposal.id) taken = true;
        }
        if (taken) {
            unmatched.add(station.name);
            continue;
        }

        JsonObject entry = matched.add<JsonObject>();
        entry["from"] = station.name;
        entry["to"] = proposal.name;
        station.id = proposal.id;
        if (proposal.name.length() > 0) station.name = proposal.name;
        if (transit::hasPosition(proposal.lat, proposal.lon)) {
            station.lat = proposal.lat;
            station.lon = proposal.lon;
        }
        station.idStale = false;
        changed = true;
    }
    remapProposalCount = 0;

    if (changed) {
        saveSettings();
        lastFetchTime = 0;  // Trigger immediate refresh
    }

    String out;
    serializeJson(doc, out);
    return out;
}

// ===== Firmware updates =====
// Where updates come from is fixed here and in config.h. Every request is
// HTTPS with certificate verification; redirects are followed by hand so that
// each hop is checked to be HTTPS and gets a fresh, verified connection.

// GET `url`, following up to FW_MAX_REDIRECTS redirects. On HTTP 200 the body
// can be read from http.getStream(). HTTP/1.0 so the body is never chunked.
int httpsGet(HTTPClient& http, WiFiClientSecure& client, String url) {
    for (int hop = 0; hop <= FW_MAX_REDIRECTS; hop++) {
        if (!url.startsWith("https://")) return -1;
        client.stop();
        client.setCACertBundle(CA_BUNDLE_START);
        http.useHTTP10(true);
        http.setReuse(false);
        http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
        http.setTimeout(15000);
        http.setUserAgent(FW_USER_AGENT);
        if (!http.begin(client, url)) return -1;
        int code = http.GET();
        if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308) return code;
        url = http.getLocation();
        http.end();
    }
    return -1;
}

// Read a small response body into `buffer`. False if it does not fit or the
// connection stalls.
bool readSmallBody(HTTPClient& http, uint8_t* buffer, size_t capacity, size_t& length) {
    length = 0;
    int expected = http.getSize();
    if (expected > (int)capacity) return false;
    WiFiClient* stream = http.getStreamPtr();
    unsigned long lastData = millis();
    while ((expected < 0 || (int)length < expected) && (stream->connected() || stream->available())) {
        int n = stream->available();
        if (n <= 0) {
            if (millis() - lastData > 10000) return false;
            delay(5);
            continue;
        }
        if (length + n > capacity) return false;
        length += stream->readBytes(buffer + length, n);
        lastData = millis();
    }
    return expected < 0 || (int)length == expected;
}

// How large an image may be: the size of the slot an update is written to.
// It differs between boards, so it is read from the partition table.
static uint32_t updateSlotSize() {
    const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
    return slot ? slot->size : 0;
}

struct FirmwareManifest {
    String version;   // "1.2.3"
    String tag;       // release tag the files belong to, e.g. "v1.2.3"
    String board;     // the board the image is for, must be this one
    String sha256;    // of the firmware image, hex
    String notes;
    uint32_t size = 0;
};

// Fetch and check the manifest of the latest release. Returns nullptr on
// success, otherwise a machine-readable reason.
const char* fetchManifest(FirmwareManifest& manifest) {
    StateRelease release;  // network only, touches no shared state
    static uint8_t body[FW_MAX_MANIFEST_SIZE];
    size_t bodyLength = 0;
    {
        WiFiClientSecure client;
        HTTPClient http;
        int code = httpsGet(http, client, FW_LATEST_URL FW_MANIFEST_NAME);
        if (code == 404) { http.end(); return "no_release"; }
        if (code != 200) { http.end(); return code < 0 ? "connection_failed" : "server_error"; }
        bool ok = readSmallBody(http, body, sizeof(body), bodyLength);
        http.end();
        if (!ok) return "bad_manifest";
    }

    JsonDocument doc;
    if (deserializeJson(doc, body, bodyLength)) return "bad_manifest";
    manifest.version = doc["version"] | "";
    manifest.tag = doc["tag"] | "";
    manifest.board = doc["board"] | "";
    manifest.sha256 = doc["sha256"] | "";
    manifest.notes = doc["notes"] | "";
    manifest.size = doc["size"] | 0;
    if (!core::isValidVersion(manifest.version.c_str()) ||
        !core::isSafeReleaseTag(manifest.tag.c_str()) ||
        !core::isHexDigest(manifest.sha256.c_str(), 32) ||
        manifest.size == 0 || manifest.size > updateSlotSize()) {
        return "bad_manifest";
    }
    // The manifest is fetched under this board's name, so it should describe
    // an image for this board. If it does not, the release was put together
    // wrongly; the image is not even downloaded. (The image itself is
    // checked again when it arrives, see installLatestFirmware().)
    if (manifest.board != boardId()) return "wrong_board";

    // With a key compiled in, the manifest must be signed. That covers the
    // version (no replaying an old release as "new") and, through the
    // checksum, the firmware itself.
    if (fwverify::signatureRequired(UPDATE_PUBLIC_KEY_PEM)) {
        uint8_t signature[FW_MAX_SIGNATURE_SIZE];
        size_t signatureLength = 0;
        WiFiClientSecure client;
        HTTPClient http;
        int code = httpsGet(http, client,
                            String(FW_DOWNLOAD_PREFIX) + manifest.tag + "/" FW_MANIFEST_NAME ".sig");
        bool ok = (code == 200) && readSmallBody(http, signature, sizeof(signature), signatureLength);
        http.end();
        if (!ok) return "signature_missing";
        uint8_t digest[32];
        mbedtls_sha256_ret(body, bodyLength, digest, 0);
        if (!fwverify::verifyDigest(UPDATE_PUBLIC_KEY_PEM, digest, signature, signatureLength)) {
            return "bad_signature";
        }
    }
    return nullptr;
}

void runFirmwareCheck() {
    if (WiFi.status() != WL_CONNECTED) {
        jobHttpCode = 503;
        jobResult = "null";
        return;
    }

    FirmwareManifest manifest;
    const char* error = fetchManifest(manifest);

    JsonDocument resp;
    resp["current_version"] = FW_VERSION;
    resp["signature_required"] = fwverify::signatureRequired(UPDATE_PUBLIC_KEY_PEM);
    if (error != nullptr) {
        resp["error"] = error;
        resp["update_available"] = false;
    } else {
        resp["latest_version"] = manifest.version;
        resp["release_notes"] = manifest.notes;
        resp["update_available"] = core::isNewerVersion(manifest.version.c_str(), FW_VERSION);
    }
    jobHttpCode = 200;
    serializeJson(resp, jobResult);
}

static void showUpdateProgress(int percent) {
    char text[20];
    snprintf(text, sizeof(text), "Update %d%%", percent);
    renderTextCentered(text, display::messageColor(displaySettings));
}

// Download and install the latest release. Blocks loop() for the duration of
// the download and feeds the watchdog itself.
static const char* installLatestFirmware() {
    StateRelease release;  // a download of a minute; the portal polls its progress meanwhile
    FirmwareManifest manifest;
    const char* error = fetchManifest(manifest);
    if (error != nullptr) return error;
    if (!core::isNewerVersion(manifest.version.c_str(), FW_VERSION)) return "up_to_date";
    esp_task_wdt_reset();

    WiFiClientSecure client;
    HTTPClient http;
    int code = httpsGet(http, client, String(FW_DOWNLOAD_PREFIX) + manifest.tag + "/" FW_ASSET_NAME);
    if (code != 200) { http.end(); return code < 0 ? "connection_failed" : "server_error"; }
    int announced = http.getSize();
    if (announced >= 0 && (uint32_t)announced != manifest.size) { http.end(); return "size_mismatch"; }

    fwState = FW_DOWNLOADING;
    showUpdateProgress(0);
    static uint8_t chunk[1024];
    // The beginning of the image is held back until it has shown that the
    // image is this firmware, built for this board. Nothing is written
    // before that.
    static core::ImageHead head;
    head.reset();
    bool writing = false;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts_ret(&sha, 0);
    WiFiClient* stream = http.getStreamPtr();
    uint32_t received = 0;
    unsigned long lastData = millis();
    error = nullptr;
    while (received < manifest.size) {
        esp_task_wdt_reset();
        int available = stream->available();
        if (available <= 0) {
            if (!stream->connected() || millis() - lastData > 20000) { error = "download_interrupted"; break; }
            delay(5);
            continue;
        }
        size_t want = min((size_t)available, min(sizeof(chunk), (size_t)(manifest.size - received)));
        size_t got = stream->readBytes(chunk, want);
        if (got == 0) continue;
        lastData = millis();
        mbedtls_sha256_update_ret(&sha, chunk, got);
        received += got;

        const uint8_t* data = chunk;
        size_t len = got;
        if (!writing) {
            const size_t taken = head.feed(data, len);
            data += taken;
            len -= taken;
            if (!head.complete()) continue;
            const core::ImageVerdict verdict =
                core::checkImageHead(head.bytes, head.length, CONFIG_IDF_FIRMWARE_CHIP_ID, boardId());
            if (verdict != core::IMAGE_OK) {
                error = verdict == core::IMAGE_WRONG_BOARD ? "wrong_board" : "not_firmware";
                break;
            }
            if (!Update.begin(manifest.size)) { error = "flash_failed"; break; }
            writing = true;
            if (Update.write(head.bytes, head.length) != head.length) { error = "flash_failed"; break; }
        }
        if (len > 0 && Update.write((uint8_t*)data, len) != len) { error = "flash_failed"; break; }
        int percent = (int)((uint64_t)received * 100 / manifest.size);
        if (percent != fwProgress) {
            fwProgress = percent;
            if (percent % 5 == 0) showUpdateProgress(percent);
        }
    }
    // An image shorter than its own beginning never got as far as the check.
    if (error == nullptr && !writing) error = "not_firmware";
    http.end();

    uint8_t digest[32];
    mbedtls_sha256_finish_ret(&sha, digest);
    mbedtls_sha256_free(&sha);

    if (error == nullptr) {
        fwState = FW_VERIFYING;
        // The checksum comes from the manifest, which is signed when a key is
        // configured. Only a matching image is made the one to boot.
        if (!core::digestEqualsHex(digest, 32, manifest.sha256.c_str())) error = "checksum_mismatch";
    }
    if (error != nullptr) {
        if (writing) Update.abort();
        return error;
    }
    if (!Update.end(false)) return "flash_failed";
    return nullptr;
}

void runFirmwareUpdate() {
    const char* error = (WiFi.status() == WL_CONNECTED) ? installLatestFirmware() : "no_wifi";
    if (error != nullptr) {
        Serial.printf("[OTA] Update failed: %s\n", error);
        fwError = error;
        fwState = FW_FAILED;
        lastFetchTime = 0;  // back to departures
        return;
    }
    Serial.println("[OTA] Update installed, restarting");
    fwProgress = 100;
    fwState = FW_INSTALLED;
    pendingRebootAt = millis() + REBOOT_DELAY;
}

// ===== Departures =====

// How many departures one station's answer may hold. The services treat the
// requested number as a minimum — everything leaving in the last requested
// minute comes back too — and Transitous lists a train once per feed that
// carries it.
#define FETCH_BATCH_MAX 24
// Asked for on top of the configured count where duplicates are expected.
#define MOTIS_DUPLICATE_MARGIN 3
// A departure this far in the past is no longer worth a row.
#define DEPARTED_GRACE_SECONDS 60
// After "too many requests" the device stays quiet for two rounds, and for
// this long at least.
#define RATE_LIMIT_PAUSE_MIN 60000
// Asked for on top of the rows shown, per 30 s between two rounds: what may
// leave a busy stop in that time.
#define POOL_RESERVE_PER_30S 3
// Asked for where most of the answer is not used, see wideAskFor(). Transitous
// is run by volunteers and limits what one request may ask.
#define WIDE_ASK_HAFAS 100
#define WIDE_ASK_MOTIS 60
#define WIDE_DEPARTURE_DURATION 60  // minutes to look ahead

// One station's answer is read into fetchBatch and the stations are merged
// into fetchMerged. Only a finished round replaces boardPool, which is what
// the panel's rows are picked from until the next one (showBoard).
// Static: together about 13 kB, which does not belong on the loop task's
// stack next to a TLS handshake.
static transit::Departure fetchBatch[FETCH_BATCH_MAX];
static transit::Departure fetchMerged[BVG_MAX_DEPARTURES];
static transit::Departure boardPool[BVG_MAX_DEPARTURES];
static size_t boardPoolCount = 0;
static int boardPerStation = 0;       // rows per station, as set when the pool was fetched
// What the pool was fetched for: the station behind each `station` index of
// its entries, and the transport types. A station that does not answer in a
// later round keeps its entries only if both still hold.
static String boardStationIds[MAX_STATIONS];
static transit::Filters boardFilters;
// The pool entries currently on the panel, in row order.
static uint8_t boardShown[BVG_MAX_DEPARTURES];
static size_t boardShownCount = 0;

// Put on the panel what the pool holds for this moment. Rows are only
// rewritten when their selection changes (`force`: or when the pool did);
// the minutes are brought up to date either way.
static void showBoard(bool force) {
    const int64_t now = (int64_t)time(nullptr);
    uint8_t picked[BVG_MAX_DEPARTURES];
    const size_t count = transit::selectBoard(boardPool, boardPoolCount, now, boardPerStation,
                                              DEPARTED_GRACE_SECONDS, picked, BVG_MAX_DEPARTURES);

    if (force || count != boardShownCount || memcmp(picked, boardShown, count) != 0) {
        for (size_t i = 0; i < count; i++) {
            const transit::Departure& in = boardPool[picked[i]];
            Departure& out = departures[i];
            out.lineName = in.line;
            out.direction = in.direction;
            out.product = in.product;
            out.when = (time_t)in.when;
            out.delaySeconds = in.delaySeconds;
            out.cancelled = in.cancelled;
        }
        memcpy(boardShown, picked, count);
        boardShownCount = count;
        departureCount = (int)count;
        // A scrolling board keeps its place, across a new round too: sent
        // back to the top every 30 seconds it would never get to the end of
        // a long list. A board that fits on the panel does not scroll, so it
        // must not be left rotated either.
        if ((int)count <= display::rowsFor(displaySettings.style)) scrollOffset = 0;
        else scrollOffset %= (int)count;
    }
    for (size_t i = 0; i < count; i++) {
        departures[i].minutesUntil = core::minutesUntil((int64_t)departures[i].when, now);
    }
}

static void clearBoard() {
    boardPoolCount = 0;
    boardShownCount = 0;
    departureCount = 0;
    scrollOffset = 0;
}

// What a round needs of a saved station, copied before the first request:
// a round takes seconds, and the web handlers may edit the list meanwhile.
struct StationSnapshot {
    String id;
    String name;
    int walkTime;
    float lat;
    float lon;
    bool idStale;
    transit::StationFilter filter;
};

static StationSnapshot snapshotOf(const Station& station) {
    return {station.id, station.name, station.walkTime, station.lat, station.lon,
            station.idStale, station.filter};
}

// Bytes of an answer as they arrive. Stream::read() returns "nothing" when
// the next packet is merely late; readBytes() waits for it.
struct BodyReader {
    Stream& body;
    int read() {
        char c;
        return body.readBytes(&c, 1) == 1 ? (uint8_t)c : -1;
    }
    size_t readBytes(char* buffer, size_t length) { return body.readBytes(buffer, length); }
};

// One station's departures, each handed to `visit` until it returns false.
// Returns what transitGet() returns.
static int requestDepartures(const transit::Provider& provider, const transit::Filters& wanted,
                             const StationSnapshot& station, transit::StopLookup lookup,
                             int64_t fromEpoch, int ask, int durationMinutes,
                             const std::function<bool(const transit::Departure&)>& visit) {
    const std::string url = transit::departuresUrl(provider, station.id.c_str(), station.lat, station.lon,
                                                   wanted, ask, fromEpoch, durationMinutes, lookup);
    if (url.empty()) return 0;

    return transitGet(url, 10000, [&](Stream& body) {
        // Parsed straight from the socket, one departure at a time. The full
        // answer is far larger than the free heap, so buffering it into a
        // String could fail outright.
        BodyReader reader{body};
        if (transit::readDepartures(provider.dialect, reader, visit) == transit::ReadResult::Malformed) {
            Serial.printf("Unreadable answer for %s\n", station.name.c_str());
            return false;
        }
        return true;
    });
}

// How many departures to ask for when only some of them will be used: those
// of chosen lines, or one of each line. The answer is read piece by piece,
// so this costs time but no memory; a busy stop has about this many an hour.
static int wideAskFor(const transit::Provider& provider) {
    return provider.dialect == transit::Dialect::Motis ? WIDE_ASK_MOTIS : WIDE_ASK_HAFAS;
}

// Ask the active source for one station's board, into fetchBatch.
// Returns what transitGet() returns; *count is how many departures were read.
static int fetchStationBoard(const transit::Provider& provider, const transit::Filters& wanted,
                             const StationSnapshot& station, transit::StopLookup lookup,
                             int64_t fromEpoch, int wanted_count, size_t* count) {
    *count = 0;
    int ask = wanted_count;
    if (provider.dialect == transit::Dialect::Motis) ask += MOTIS_DUPLICATE_MARGIN;
    if (ask > FETCH_BATCH_MAX) ask = FETCH_BATCH_MAX;
    int duration = BVG_DEPARTURE_DURATION;

    // With some lines chosen, the next departures of this stop may all be
    // others: ask for more, and further ahead, and keep the chosen ones.
    const transit::StationFilter& filter = station.filter;
    const size_t enough = (size_t)ask;
    if (!filter.empty()) {
        ask = wideAskFor(provider);
        duration = WIDE_DEPARTURE_DURATION;
    }

    return requestDepartures(provider, wanted, station, lookup, fromEpoch, ask, duration,
                             [&](const transit::Departure& departure) {
        if (!filter.shows(departure)) return true;
        fetchBatch[(*count)++] = departure;
        return *count < (filter.empty() ? (size_t)FETCH_BATCH_MAX : enough);
    });
}

static void markStationIdStale(const String& id) {
    for (int i = 0; i < stationCount && i < MAX_STATIONS; i++) {
        if (stations[i].id == id) stations[i].idStale = true;
    }
}

void fetchDepartures() {
    if (WiFi.status() != WL_CONNECTED) return;
    if (stationCount == 0) {
        clearBoard();  // the last station was removed
        lastSuccessfulFetch = millis();  // nothing to ask is not an outage
        return;
    }

    const transit::Provider& provider = *activeProvider;

    static const transit::Provider* lastProvider = nullptr;
    static bool rateLimited = false;
    static unsigned long rateLimitedAt = 0;
    // Set when the source answered 404 to a lookup by position as well. That
    // is no longer about one stop (a place without stops gives an empty
    // board, not an error): the endpoint itself is gone. Asking twice per
    // station from then on would only double the failing requests.
    static bool positionLookupFails = false;

    if (lastProvider != &provider) {
        // The source was changed: nothing on the panel belongs to this one,
        // and whatever the previous one said about request limits is moot.
        if (lastProvider != nullptr) clearBoard();
        lastProvider = &provider;
        rateLimited = false;
        positionLookupFails = false;
        lastRound = Round::None;
    }

    if (rateLimited) {
        const unsigned long pause = max((unsigned long)RATE_LIMIT_PAUSE_MIN, 2UL * provider.refreshMs);
        if (millis() - rateLimitedAt < pause) return;
        rateLimited = false;
    }

    // Every "in N minutes" is measured against this clock, and the requests
    // ask for departures "from now on". Before SNTP has answered both would
    // be about 1970.
    if (!core::isPlausibleEpoch((int64_t)time(nullptr))) {
        Serial.println("Clock not set yet — not fetching departures");
        return;
    }

    const transit::Filters wanted = filters;
    if (!wanted.any()) {
        // Every transport type is switched off: an empty board is the answer.
        clearBoard();
        lastSuccessfulFetch = millis();
        return;
    }

    StationSnapshot stops[MAX_STATIONS];
    int stopCount = 0;
    for (int i = 0; i < stationCount && i < MAX_STATIONS; i++) {
        stops[stopCount++] = snapshotOf(stations[i]);
    }

    int perStation = depCountSetting;
    if (perStation < 1) perStation = 1;

    // Saved under another source, a station's ID means nothing here, so
    // there is nothing to ask; the page offers to carry the station over.
    int toAsk = 0;
    for (int s = 0; s < stopCount; s++) {
        if (transit::idFitsDialect(stops[s].id.c_str(), provider.dialect)) toAsk++;
    }
    if (toAsk == 0) {
        clearBoard();
        lastSuccessfulFetch = millis();  // nothing to ask is not an outage
        return;
    }

    // The panel shows `perStation` rows per station, but the board has to
    // last until the next round, and at a busy stop several of those rows
    // have left by then — the more, the longer the source's interval. So
    // more is fetched than shown, as far as the pool has room for this many
    // stations: none once the rows per station reach the pool's size divided
    // by the stations asked (15, 10, 7, 6 rows for two to five stations).
    // One request holds FETCH_BATCH_MAX at most, duplicates included.
    int perStationPool = perStation + POOL_RESERVE_PER_30S * (int)((provider.refreshMs + 29999) / 30000);
    const int poolShare = BVG_MAX_DEPARTURES / toAsk;
    if (perStationPool > poolShare) perStationPool = max(perStation, poolShare);

    // Keep the previous departures on screen until at least one station has
    // answered. Clearing up front meant a single failed poll blanked the panel.
    bool anySuccess = false;
    size_t mergedCount = 0;
    int asked = 0;
    // Per station of this round: did the source settle what its rows are?
    // True for an answer and for "no such stop"; false for a request that
    // failed or was never made.
    bool settled[MAX_STATIONS] = {};

    for (int s = 0; s < stopCount; s++) {
        const StationSnapshot& station = stops[s];

        if (!transit::idFitsDialect(station.id.c_str(), provider.dialect)) {
            Serial.printf("Station %s: belongs to another source, skipped\n", station.name.c_str());
            continue;
        }

        // Of the transport types that are switched on, those this station's
        // chosen lines have. None: it has nothing to show, and that is an
        // answer that needs no request.
        const transit::Filters stationWanted = station.filter.narrow(wanted);
        if (!stationWanted.any()) {
            settled[s] = true;
            anySuccess = true;
            continue;
        }

        // Small delay between multi-station fetches to avoid rate limiting
        if (asked++ > 0) idle(200);

        // Ask from "now plus the walk" rather than from now: with everything
        // in the next few minutes out of reach, a request from now would
        // spend its whole allowance on departures that are then thrown away.
        const int64_t now = (int64_t)time(nullptr);
        const int64_t from = now + (int64_t)station.walkTime * 60;

        const bool located = transit::hasPosition(station.lat, station.lon);
        transit::StopLookup lookup = (station.idStale && located) ? transit::StopLookup::ByPosition
                                                                  : transit::StopLookup::ById;
        size_t got = 0;
        int code = fetchStationBoard(provider, stationWanted, station, lookup, from, perStationPool, &got);
        esp_task_wdt_reset();  // multi-station polls can approach the WDT window

        if (code == 404 && provider.dialect == transit::Dialect::Motis &&
            lookup == transit::StopLookup::ById && located && !positionLookupFails) {
            // MOTIS IDs carry the name of the dataset they came from, and
            // some of those names change when the dataset is replaced (one
            // has the year in it). The ID is then gone for good, but the stop
            // is still where it was: ask for the board at its position, and
            // keep doing so until the station is looked up again.
            code = fetchStationBoard(provider, stationWanted, station, transit::StopLookup::ByPosition,
                                     from, perStationPool, &got);
            esp_task_wdt_reset();
            if (code == HTTP_CODE_OK) {
                markStationIdStale(station.id);
                Serial.printf("Station %s: ID no longer known, fetched by position\n", station.name.c_str());
            } else if (code == 404) {
                positionLookupFails = true;
                Serial.println("Lookup by position answers 404 as well, not trying it again on this source");
            }
        }

        settled[s] = (code == HTTP_CODE_OK || code == 404);
        if (code == HTTP_CODE_OK) {
            anySuccess = true;
            if (provider.dialect == transit::Dialect::Motis) {
                got = transit::dedupeDepartures(fetchBatch, got);
            }
            int kept = 0;
            for (size_t i = 0; i < got && kept < perStationPool; i++) {
                transit::Departure& dep = fetchBatch[i];
                if (dep.when < now - DEPARTED_GRACE_SECONDS) continue;
                // What is out of reach on foot stays out when the board is
                // picked (the request already starts after the walk; this
                // catches what a source returns regardless).
                dep.station = (uint8_t)s;
                dep.walkMinutes = (uint8_t)constrain(station.walkTime, 0, 255);
                // Sorted in as it arrives, and capped by time: when the pool
                // is full, the latest departure makes room — not whichever
                // station happened to be asked last.
                mergedCount = transit::insertByTime(fetchMerged, mergedCount, BVG_MAX_DEPARTURES, dep);
                kept++;
            }
            Serial.printf("Station %s: OK (%d deps)\n", station.name.c_str(), kept);
        } else if (code == 429) {
            Serial.printf("Rate limited for %s, pausing\n", station.name.c_str());
            rateLimited = true;
            rateLimitedAt = millis();
            break;  // Don't hammer the API
        } else {
            Serial.printf("API error for %s: %d\n", station.name.c_str(), code);
        }
    }

    if (!anySuccess) {
        lastRound = Round::Failed;
        Serial.println("All stations failed — keeping previous departures");
        return;
    }

    // A station that did not answer this round keeps what the last one
    // fetched for it. The pool is fetched to last longer than one round, and
    // one timeout should not take a station off the board until the next.
    if (wanted == boardFilters) {
        const int64_t now = (int64_t)time(nullptr);
        for (int s = 0; s < stopCount; s++) {
            if (settled[s] || !transit::idFitsDialect(stops[s].id.c_str(), provider.dialect)) continue;
            int previous = -1;
            for (int o = 0; o < MAX_STATIONS; o++) {
                if (boardStationIds[o].length() > 0 && boardStationIds[o] == stops[s].id) {
                    previous = o;
                    break;
                }
            }
            if (previous < 0) continue;
            for (size_t i = 0; i < boardPoolCount; i++) {
                if (boardPool[i].station != previous) continue;
                if (boardPool[i].when < now - DEPARTED_GRACE_SECONDS) continue;
                // The choice of lines may have changed since.
                if (!stops[s].filter.shows(boardPool[i])) continue;
                transit::Departure dep = boardPool[i];
                dep.station = (uint8_t)s;
                dep.walkMinutes = (uint8_t)constrain(stops[s].walkTime, 0, 255);
                mergedCount = transit::insertByTime(fetchMerged, mergedCount, BVG_MAX_DEPARTURES, dep);
            }
        }
    }

    memcpy(boardPool, fetchMerged, mergedCount * sizeof(boardPool[0]));
    boardPoolCount = mergedCount;
    boardPerStation = perStation;
    for (int s = 0; s < MAX_STATIONS; s++) boardStationIds[s] = (s < stopCount) ? stops[s].id : String();
    boardFilters = wanted;
    showBoard(true);
    lastRound = Round::Answered;
    lastSuccessfulFetch = millis();
    Serial.printf("Departures fetched: %u, on the board: %d\n", (unsigned)mergedCount, departureCount);
}

// Which lines leave from the saved station jobParam within the next hour?
void runStationLines() {
    jobResult = "null";
    if (WiFi.status() != WL_CONNECTED) {
        jobHttpCode = 503;
        return;
    }
    const transit::Provider& provider = *activeProvider;
    StationSnapshot station;
    bool found = false;
    for (int i = 0; i < stationCount && !found; i++) {
        if (stations[i].id != jobParam) continue;
        station = snapshotOf(stations[i]);
        found = true;
    }
    if (!found || !transit::idFitsDialect(station.id.c_str(), provider.dialect)) {
        jobHttpCode = 404;
        return;
    }

    // Every transport type, also those that are switched off: what is chosen
    // here should not depend on them.
    const transit::Filters all;
    const transit::StopLookup lookup =
        (station.idStale && transit::hasPosition(station.lat, station.lon))
            ? transit::StopLookup::ByPosition : transit::StopLookup::ById;
    transit::LineCollector lines;
    int code = requestDepartures(provider, all, station, lookup, (int64_t)time(nullptr),
                                 wideAskFor(provider), WIDE_DEPARTURE_DURATION,
                                 [&lines](const transit::Departure& departure) {
        lines.add(departure);
        return true;
    });
    if (code == TRANSIT_BAD_BODY) code = 500;
    else if (code <= 0) code = 502;
    jobHttpCode = code;
    if (code != 200) return;
    JsonDocument doc;
    lines.write(doc);
    jobResult = "";
    serializeJson(doc, jobResult);
}

// A fetch stamps each departure with its time. What the panel shows is
// measured against the clock now, not against when the answer arrived: the
// minutes that are left, and which departures are still worth a row. Matters
// most where the source is only asked every two minutes.
void refreshBoard() {
    if (!core::isPlausibleEpoch((int64_t)time(nullptr))) return;
    showBoard(false);
}

// ===== Display Rendering =====
// The designs themselves live in lib/display (pure code, unit tested on the
// host). Here they are fed with the departures and the result is put on the
// panel.

// Copies the frame to the panel. Only pixels that differ from what the panel
// already shows are written: an unchanged picture costs nothing, and the
// panel is never blanked between two frames, which used to show as flicker.
// Every PANEL_REFRESH_INTERVAL all pixels are written, and so they are when
// the panel is stale: after a change of brightness on a driver that dims by
// darkening the colours it is handed.
void presentFrame() {
    static unsigned long lastFullRefresh = 0;
    const unsigned long nowMs = millis();
    // For a display that hangs upside down. `shownFrame` stays upright: the
    // portal's preview shows what a viewer sees.
    static bool lastRotated = false;
    const bool rotated = rotateDisplay;
    const bool all = panelStale || rotated != lastRotated ||
                     nowMs - lastFullRefresh >= PANEL_REFRESH_INTERVAL;
    lastRotated = rotated;
    if (all) lastFullRefresh = nowMs;
    panelStale = false;

    const display::Color* next = frame.data();
    const display::Color* current = shownFrame.data();
    bool changed = false;
    for (int y = 0; y < display::kHeight; y++) {
        for (int x = 0; x < display::kWidth; x++) {
            const int i = y * display::kWidth + x;
            const bool differs = next[i] != current[i];
            if (!differs && !all) continue;
            changed = changed || differs;
            if (rotated) panel::drawPixel(display::kWidth - 1 - x, display::kHeight - 1 - y, next[i]);
            else panel::drawPixel(x, y, next[i]);
        }
    }
    if (changed || all) panel::show();
    if (!changed) return;
    xSemaphoreTake(frameLock, portMAX_DELAY);
    shownFrame = frame;
    xSemaphoreGive(frameLock);
}

// A QR code for `text`. Working one out takes a moment and the screens are
// redrawn many times a second, so the last one is kept.
static const display::QrCode& qrCodeFor(const String& text) {
    static String current;
    static display::QrCode code;
    if (text != current) {
        current = text;
        code = display::QrCode();
        display::makeQrCode(text.c_str(), &code);
    }
    return code;
}

// Says why there are no departures to show, and what to do about it.
static void renderBoardNote(const display::Settings& settings) {
    core::BoardFacts facts;
    facts.wifi = (WiFi.status() == WL_CONNECTED);
    facts.clock = ntpSynced;
    facts.stations = stationCount;
    for (int i = 0; i < stationCount; i++) {
        if (transit::idFitsDialect(stations[i].id.c_str(), activeProvider->dialect)) facts.usableStations++;
    }
    facts.anyProduct = filters.any();
    facts.answered = (lastRound == Round::Answered);
    facts.failed = (lastRound == Round::Failed);

    const display::Color color = display::messageColor(settings);
    const String ip = WiFi.localIP().toString();
    // At most 25 characters per line, 18 next to a QR code.
    const char* first = "";
    const char* second = nullptr;
    switch (core::boardNote(facts)) {
        case core::BoardNote::NoWifi:
            first = "Kein WLAN, suche weiter:";
            second = wifiSSID.c_str();
            break;
        case core::BoardNote::NoClock:
            first = "Warte auf die Uhrzeit...";
            break;
        case core::BoardNote::NoStation: {
            // The next step is in the portal: a phone gets there by camera.
            const char* const lines[] = { "Station suchen:", ip.c_str() };
            display::drawQrMessage(frame, qrCodeFor(portalUrl()), lines, 2, color);
            presentFrame();
            return;
        }
        case core::BoardNote::OtherSource:
            first = "Stationen neu zuordnen:";
            second = ip.c_str();
            break;
        case core::BoardNote::AllFiltered:
            first = "Alle Verkehrsmittel";
            second = "sind ausgeschaltet";
            break;
        case core::BoardNote::NoDepartures:
            first = "Zurzeit keine Abfahrten";
            break;
        case core::BoardNote::Unreachable:
            first = "Fahrplan antwortet nicht";
            second = "Neuer Versuch gleich";
            break;
        case core::BoardNote::Waiting:
            first = "Lade Abfahrten...";
            break;
    }
    const char* const lines[] = { first, second };
    display::drawMessage(frame, lines, second ? 2 : 1, color);
    presentFrame();
}

// While somebody holds the buttons for a factory reset: say so, and count
// down. True if that is what the panel shows now.
bool renderResetCountdown() {
    const int seconds = resetCountdown.show(resetHeldFor, millis());
    if (seconds == 0) return false;
    const String countdown = "Werksreset in " + String(seconds) + " s";
    const char* const lines[] = { countdown.c_str(), "Loslassen: abbrechen" };
    display::drawMessage(frame, lines, 2, display::rgb(255, 0, 0));
    presentFrame();
    return true;
}

// The pictures to check a freshly wired panel with, one after the other.
// True while they run.
bool renderTestPicture() {
    const unsigned long since = testPictureSince;
    if (since == 0) return false;
    if (renderResetCountdown()) return true;
    const unsigned long step = (millis() - since) / TEST_PICTURE_STEP;
    if (step >= (unsigned long)display::kTestPatternSteps * TEST_PICTURE_ROUNDS) {
        testPictureSince = 0;
        return false;
    }
    display::drawTestPattern(frame, (int)(step % display::kTestPatternSteps));
    presentFrame();
    return true;
}

// `steady` draws everything that blinks in its lit state: for a picture that
// stays on the panel for a while, see showSteadyFrame().
void renderDisplay(bool steady) {
    // One copy per frame: the web server task may change the design while
    // this frame is being drawn.
    const display::Settings settings = displaySettings;
    const int rows = display::rowsFor(settings.style);
    const unsigned long nowMs = millis();

    if (renderResetCountdown()) return;
    if (noticeText.length() > 0) {
        if (nowMs - noticeSince < NOTICE_DURATION) {
            renderTextCentered(noticeText.c_str(), display::messageColor(settings));
            return;
        }
        noticeText = "";
    }

    // `departures` is what showBoard() put on the board: once a second it
    // picks what is still to come and brings the minutes up to date, so the
    // countdown runs between two polls and a vehicle that has left drops off.
    if (departureCount == 0) {
        renderBoardNote(settings);
        return;
    }

    // Scrolling moves the window on by one departure every scrollSpeedSetting
    // milliseconds, round and round through all of them.
    static unsigned long lastScrollStep = 0;
    if (!scrollEnabled || departureCount <= rows) {
        scrollOffset = 0;
        lastScrollStep = nowMs;
    } else if (nowMs - lastScrollStep >= (unsigned long)scrollSpeedSetting) {
        scrollOffset++;
        lastScrollStep = nowMs;
    }
    scrollOffset %= departureCount;

    display::DepartureView views[display::kMaxRows];
    int count = 0;
    for (; count < rows && count < departureCount; count++) {
        const Departure& dep = departures[(scrollOffset + count) % departureCount];
        display::DepartureView& view = views[count];
        view.line = dep.lineName.c_str();
        view.direction = dep.direction.c_str();
        view.product = dep.product.c_str();
        view.minutes = dep.minutesUntil;
        view.delaySeconds = dep.delaySeconds;
        view.cancelled = dep.cancelled;
        // Its place in the list, for the design that numbers the departures.
        view.position = (uint8_t)((scrollOffset + count) % departureCount + 1);
        // The clock time, for the designs that show one. Without a set clock
        // there is no telling it, and those designs fall back to minutes.
        struct tm due;
        if (ntpSynced && dep.when > 0 && localtime_r(&dep.when, &due)) {
            view.hasTime = true;
            view.hour = (uint8_t)due.tm_hour;
            view.minute = (uint8_t)due.tm_min;
            view.second = (uint8_t)due.tm_sec;
        }
    }

    display::FrameState state;
    state.nowMs = nowMs;
    state.stale = (lastSuccessfulFetch > 0 && nowMs - lastSuccessfulFetch > STALE_DATA_THRESHOLD);
    state.steady = steady;
    // One line at this stop: of all departures, not of the rows on the
    // panel, so that the line does not come and go while they scroll.
    state.singleLine = true;
    for (int i = 1; i < departureCount; i++) {
        if (departures[i].lineName != departures[0].lineName) {
            state.singleLine = false;
            break;
        }
    }
    // time() and localtime_r() instead of getLocalTime(): that one waits for
    // up to five seconds while the clock is not set.
    const time_t wallNow = time(nullptr);
    struct tm wall;
    if (ntpSynced && localtime_r(&wallNow, &wall)) {
        state.clock.valid = true;
        state.clock.hour = (uint8_t)wall.tm_hour;
        state.clock.minute = (uint8_t)wall.tm_min;
        state.clock.weekday = (uint8_t)wall.tm_wday;
        state.clock.day = (uint8_t)wall.tm_mday;
        state.clock.month = (uint8_t)(wall.tm_mon + 1);
        state.clock.year = (uint16_t)(wall.tm_year + 1900);
    }
    display::renderDepartures(frame, settings, views, count, state);
    presentFrame();
}

// Called before loop() is busy with a network request for up to a few
// seconds and cannot redraw. Without it, a departure that blinks ("sofort")
// would stay dark for all of that time whenever the request starts in the
// dark half of the blink.
void showSteadyFrame() {
    if (appMode != MODE_RUNNING || power.isDark() || testPictureSince != 0) return;
    // The board is not kept up to date while the display sleeps or loop() is
    // busy. This picture stays for seconds, so it must not show last night's
    // departures on the morning's first request.
    refreshBoard();
    renderDisplay(true);
}

// One line of status text in the middle of the display.
void renderTextCentered(const char* text, uint16_t color) {
    const char* const lines[] = { text };
    display::drawMessage(frame, lines, 1, color);
    presentFrame();
}

void renderSetupScreen() {
    if (renderResetCountdown()) return;
    const display::Color color = display::messageColor(displaySettings);
    // With a saved network this is not the first setup but a network that
    // cannot be reached: every other time, say which.
    if (wifiSSID.length() > 0 && (millis() / 4000) % 2 == 1) {
        const char* const lines[] = { "WLAN nicht erreichbar:", wifiSSID.c_str(), "Suche weiter..." };
        display::drawMessage(frame, lines, 3, color);
        presentFrame();
        return;
    }
    // The code joins the hotspot; the phone then opens the portal by itself.
    const String address = WiFi.softAPIP().toString();
    const char* const lines[] = { "WLAN beitreten:", AP_SSID, address.c_str() };
    display::drawQrMessage(frame, qrCodeFor("WIFI:T:nopass;S:" AP_SSID ";;"), lines, 3, color);
    presentFrame();
}

// ===== Settings Persistence =====
void loadSettings() {
    prefs.begin(PREFS_NAMESPACE, true);
    wifiSSID = prefs.getString("ssid", "");
    wifiPassword = prefs.getString("pass", "");
    // Settings written before the version existed count as version 1.
    // Rules for changing the stored format:
    //  - adding a key needs no migration, its default applies;
    //  - changing the meaning of a key needs a new version and a step here
    //    that rewrites the old value;
    //  - a newer version than this firmware knows (after going back to an
    //    older firmware) is read as far as the keys are known.
    int storedVersion = prefs.getInt("cfgVer", 1);
    if (storedVersion > SETTINGS_SCHEMA_VERSION) {
        Serial.printf("[Settings] Stored version %d is newer than %d, reading known keys only\n",
                      storedVersion, SETTINGS_SCHEMA_VERSION);
    }

    // Every value is brought into its valid range on load: flash contents
    // may come from another firmware version or be damaged, and must never
    // be able to index past an array or stall the display.
    stationCount = constrain(prefs.getInt("stCount", 0), 0, MAX_STATIONS);

    depCountSetting = constrain(prefs.getInt("depCount", 6), 1, 15);
    scrollEnabled = prefs.getBool("scrollOn", false);
    scrollSpeedSetting = constrain(prefs.getInt("scrollSpd", 3000), 1000, 10000);
    sleepEnabled = prefs.getBool("sleepOn", false);
    // One night for every day is how older firmware stored it; the plan with
    // a night per weekday, once there is one, says the rest.
    for (core::Night& night : nightPlan.days) {
        night.start = constrain(prefs.getInt("sleepStart", 22), 0, 23);
        night.end = constrain(prefs.getInt("sleepEnd", 6), 0, 23);
    }
    if (prefs.isKey("nightPlan")) {
        core::parseNightPlan(prefs.getString("nightPlan", "").c_str(), &nightPlan);
    }
    nightDim = prefs.getBool("nightDim", false);
    nightBrightness = constrain(prefs.getInt("nightBri", 15), MIN_BRIGHTNESS, MAX_BRIGHTNESS);
    rotateDisplay = prefs.getBool("rotate180", ROTATE_DEFAULT);
    // Clamped on load too: a value saved by firmware without the limit must
    // not keep drawing more current than the power path is rated for.
    brightnessSetting = constrain(prefs.getInt("brightness", 80), MIN_BRIGHTNESS, MAX_BRIGHTNESS);
    selectProvider(prefs.getString("apiHost", TRANSIT_DEFAULT_HOST));

    filters.suburban = prefs.getBool("fSuburban", true);
    filters.subway   = prefs.getBool("fSubway", true);
    filters.tram     = prefs.getBool("fTram", true);
    filters.bus      = prefs.getBool("fBus", true);
    filters.ferry    = prefs.getBool("fFerry", true);
    filters.express  = prefs.getBool("fExpress", true);
    filters.regional = prefs.getBool("fRegional", true);

    authEnabled = prefs.getBool("authOn", false);
    authPassword = prefs.getString("authPass", "");
    // "Protected, but with an empty password" would lock nobody out and
    // everybody in at the same time; treat it as not protected.
    if (authPassword.length() == 0) authEnabled = false;

    // Design. Stored by name, so that adding or reordering designs in a later
    // firmware cannot change what this device shows. A name this firmware
    // does not know and a colour that is out of range leave the default.
    displaySettings = display::Settings();
    if (prefs.isKey("dStyle")) {
        display::styleFromId(prefs.getString("dStyle", "").c_str(), &displaySettings.style);
    }
    if (prefs.isKey("dTheme")) {
        display::themeFromId(prefs.getString("dTheme", "").c_str(), &displaySettings.theme);
    }
    uint32_t customColor = prefs.getUInt("dColor", display::kDefaultCustomColor);
    if (display::isUsableLedColor(customColor)) displaySettings.customColor = customColor;
    displaySettings.blinkArriving = prefs.getBool("dBlink", false);

    int loaded = 0;
    for (int i = 0; i < stationCount; i++) {
        String id = prefs.getString(("st_id_" + String(i)).c_str(), "");
        if (id.length() == 0) continue;  // skip a damaged entry, keep the rest
        stations[loaded].id = id;
        stations[loaded].name = prefs.getString(("st_nm_" + String(i)).c_str(), "");
        stations[loaded].walkTime =
            constrain(prefs.getInt(("st_wt_" + String(i)).c_str(), 0), 0, MAX_WALK_TIME);
        // Absent for stations saved by a firmware that did not store positions.
        float lat = prefs.getFloat(("st_la_" + String(i)).c_str(), NAN);
        float lon = prefs.getFloat(("st_lo_" + String(i)).c_str(), NAN);
        if (!transit::hasPosition(lat, lon)) lat = lon = NAN;
        stations[loaded].lat = lat;
        stations[loaded].lon = lon;
        stations[loaded].idStale = false;
        // Absent as long as nothing was chosen.
        stations[loaded].filter = transit::StationFilter();
        if (prefs.isKey(("st_ln_" + String(i)).c_str())) {
            const String lines = prefs.getString(("st_ln_" + String(i)).c_str(), "");
            const String hidden = prefs.getString(("st_hd_" + String(i)).c_str(), "");
            if (transit::isValidStationFilter(lines.c_str(), hidden.c_str())) {
                stations[loaded].filter.lines = lines.c_str();
                stations[loaded].filter.hidden = hidden.c_str();
            }
        }
        loaded++;
    }
    stationCount = loaded;
    prefs.end();
    
    Serial.println("Loaded " + String(stationCount) + " stations, SSID: " + wifiSSID);
}

void saveSettings() {
    prefs.begin(PREFS_NAMESPACE, false);
    prefs.putInt("cfgVer", SETTINGS_SCHEMA_VERSION);
    prefs.putString("ssid", wifiSSID);
    prefs.putString("pass", wifiPassword);
    prefs.putInt("stCount", stationCount);
    prefs.putInt("depCount", depCountSetting);
    prefs.putBool("scrollOn", scrollEnabled);
    prefs.putInt("scrollSpd", scrollSpeedSetting);
    prefs.putBool("sleepOn", sleepEnabled);
    // Monday's hours under the old names, for an older firmware to find.
    prefs.putInt("sleepStart", nightPlan.days[1].start);
    prefs.putInt("sleepEnd", nightPlan.days[1].end);
    char nights[core::kNightPlanTextBytes];
    core::formatNightPlan(nightPlan, nights);
    prefs.putString("nightPlan", nights);
    prefs.putBool("nightDim", nightDim);
    prefs.putInt("nightBri", nightBrightness);
    prefs.putBool("rotate180", rotateDisplay);
    prefs.putInt("brightness", brightnessSetting);
    prefs.putString("apiHost", apiHost);

    prefs.putBool("fSuburban", filters.suburban);
    prefs.putBool("fSubway", filters.subway);
    prefs.putBool("fTram", filters.tram);
    prefs.putBool("fBus", filters.bus);
    prefs.putBool("fFerry", filters.ferry);
    prefs.putBool("fExpress", filters.express);
    prefs.putBool("fRegional", filters.regional);

    prefs.putBool("authOn", authEnabled);
    prefs.putString("authPass", authPassword);

    prefs.putString("dStyle", display::styleId(displaySettings.style));
    prefs.putString("dTheme", display::themeId(displaySettings.theme));
    prefs.putUInt("dColor", displaySettings.customColor);
    prefs.putBool("dBlink", displaySettings.blinkArriving);

    for (int i = 0; i < stationCount; i++) {
        prefs.putString(("st_id_" + String(i)).c_str(), stations[i].id);
        prefs.putString(("st_nm_" + String(i)).c_str(), stations[i].name);
        prefs.putInt(("st_wt_" + String(i)).c_str(), stations[i].walkTime);
        prefs.putFloat(("st_la_" + String(i)).c_str(), stations[i].lat);
        prefs.putFloat(("st_lo_" + String(i)).c_str(), stations[i].lon);
        if (stations[i].filter.empty()) {
            prefs.remove(("st_ln_" + String(i)).c_str());
            prefs.remove(("st_hd_" + String(i)).c_str());
        } else {
            prefs.putString(("st_ln_" + String(i)).c_str(), stations[i].filter.lines.c_str());
            prefs.putString(("st_hd_" + String(i)).c_str(), stations[i].filter.hidden.c_str());
        }
    }
    // Drop the entries of stations that were removed, so their data does not
    // stay in flash and cannot come back through a damaged counter.
    for (int i = stationCount; i < MAX_STATIONS; i++) {
        prefs.remove(("st_id_" + String(i)).c_str());
        prefs.remove(("st_nm_" + String(i)).c_str());
        prefs.remove(("st_wt_" + String(i)).c_str());
        prefs.remove(("st_la_" + String(i)).c_str());
        prefs.remove(("st_lo_" + String(i)).c_str());
        prefs.remove(("st_ln_" + String(i)).c_str());
        prefs.remove(("st_hd_" + String(i)).c_str());
    }
    prefs.end();
}

void factoryReset() {
    Serial.println("[RESET] Factory reset triggered!");
    renderTextCentered("RESET...", display::rgb(255, 0, 0));
    delay(1000);
    prefs.begin(PREFS_NAMESPACE, false);
    prefs.clear();
    prefs.end();
    // The WiFi stack keeps its own copy of the last credentials in NVS; a
    // device that is given away should not carry the old network's password.
    WiFi.disconnect(true, true);
    delay(500);
    ESP.restart();
}
