/**
 * BVG Departure Display - ESP32 Firmware
 * 
 * Features:
 * - HUB75 LED Matrix (128x32) via DMA
 * - WiFi captive portal for initial setup
 * - Web interface for station configuration
 * - Real-time BVG departure data
 */

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ESPAsyncWebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <ESPmDNS.h>

#include "config.h"
#include "core_http.h"
#include "core_time.h"
#include "font.h"
#include "web_portal.h"

// ===== Globals =====
MatrixPanel_I2S_DMA* matrix = nullptr;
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
};

struct Departure {
    String lineName;
    String direction;
    String product;
    int minutesUntil;
    int delaySeconds;
    bool cancelled;
};

Station stations[MAX_STATIONS];
int stationCount = 0;
int activeStationIdx = 0;
Departure departures[BVG_MAX_DEPARTURES];
int departureCount = 0;
int depCountSetting = 6;
bool scrollEnabled = false;       // Scroll disabled by default: show first 3
int scrollSpeedSetting = 3000;    // ms between scroll steps

String wifiSSID = "";
String wifiPassword = "";
unsigned long lastFetchTime = 0;

// Sleep mode
bool sleepEnabled = false;
int sleepStartHour = 22;  // 0-23
int sleepEndHour = 6;     // 0-23
bool displaySleeping = false;

// Brightness
int brightnessSetting = 80;  // 0-255

// API provider
String apiHost = BVG_API_HOST_DEFAULT;

// Transport type filters — mirrors the web app's filter set so the ESP32
// board and the browser show the same lines when both are configured.
struct TransportFilters {
    bool suburban = true;
    bool subway = true;
    bool tram = true;
    bool bus = true;
    bool ferry = true;
    bool express = true;
    bool regional = true;
};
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

// Appends the filter query params shared by every departures request.
String filterQueryParams() {
    String q;
    q += "&suburban=" + String(filters.suburban ? "true" : "false");
    q += "&subway="   + String(filters.subway   ? "true" : "false");
    q += "&tram="     + String(filters.tram     ? "true" : "false");
    q += "&bus="      + String(filters.bus      ? "true" : "false");
    q += "&ferry="    + String(filters.ferry    ? "true" : "false");
    q += "&express="  + String(filters.express  ? "true" : "false");
    q += "&regional=" + String(filters.regional ? "true" : "false");
    return q;
}

// Stale data tracking
unsigned long lastSuccessfulFetch = 0;  // millis() of last successful API response
#define STALE_DATA_THRESHOLD 300000     // 5 minutes in ms

// Factory reset button
#define RESET_BUTTON_PIN 0  // BOOT button on most ESP32 dev boards
#define RESET_HOLD_TIME 5000  // Hold 5 seconds to factory reset

// ===== Deferred work =====
// AsyncWebServer callbacks run on the AsyncTCP task. That task has a small
// stack and must never block: an HTTPS request there stalls every other
// connection for the duration of the TLS handshake and can overflow the stack.
// Handlers therefore queue the work and loop() carries it out.
enum JobType { JOB_NONE, JOB_STATION_SEARCH, JOB_FIRMWARE_CHECK };
JobType jobType = JOB_NONE;
String jobParam;
String jobResult;
int jobHttpCode = 0;
bool jobFinished = false;
unsigned long jobFinishedAt = 0;
#define JOB_RESULT_TTL 60000  // ms a finished result is kept if nobody polls

// Reboots are also deferred, so the HTTP response is actually flushed first.
unsigned long pendingRebootAt = 0;
bool pendingFactoryReset = false;
#define REBOOT_DELAY 800  // ms to let the response drain before restarting

// Set at the start of each /api/firmware/upload request once checkAuth()
// passes; both of that endpoint's callbacks consult it (see the handler).
bool otaUploadAuthorized = false;

unsigned long lastScrollTime = 0;
unsigned long lastWifiCheck = 0;
int scrollOffset = 0;
bool ntpSynced = false;

// ===== Forward Declarations =====
void setupMatrix();
void setupAP();
void setupWebServer();
void connectWiFi();
void checkWiFiReconnect();
void enterRunningMode();
void superviseUpdate();
bool timeIsValid();
void syncNTP();
void fetchDepartures();
void parseDeparturesAppend(Stream& stream);
void sortDepartures();
void renderDisplay();
void renderDepartureRow(const Departure& dep, int y);
void renderSetupScreen();
void renderTextCentered(const char* text, uint16_t color);
void loadSettings();
void saveSettings();
void factoryReset();
uint16_t getLineColor(const String& product, const String& lineName);
String urlEncode(const String& str);
void processPendingJob();
void runStationSearch();
void runFirmwareCheck();
bool checkAuth(AsyncWebServerRequest* request);
bool guardWrite(AsyncWebServerRequest* request);
String portalUrl();

// ===== Setup =====
void setup() {
    Serial.begin(115200);
    Serial.println("\n=== Abfahrtsmonitor Starting ===");

    // Factory reset button (BOOT pin)
    pinMode(RESET_BUTTON_PIN, INPUT_PULLUP);

    setupMatrix();
    loadSettings();
    matrix->setBrightness8(brightnessSetting);

    if (wifiSSID.length() > 0) {
        // Try connecting to saved WiFi
        renderTextCentered("Verbinde...", matrix->color565(255, 204, 0));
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
void loop() {
    // Feed watchdog
    esp_task_wdt_reset();

    // Deferred reboot requested by a web handler
    if (pendingRebootAt != 0 && millis() >= pendingRebootAt) {
        pendingRebootAt = 0;
        if (pendingFactoryReset) factoryReset();
        else ESP.restart();
    }

    // Network work handed over by the (non-blocking) web handlers
    processPendingJob();

    // Check factory reset button (BOOT button held for 5 seconds)
    static unsigned long resetBtnStart = 0;
    if (digitalRead(RESET_BUTTON_PIN) == LOW) {
        if (resetBtnStart == 0) resetBtnStart = millis();
        if (millis() - resetBtnStart >= RESET_HOLD_TIME) {
            factoryReset();
        }
    } else {
        resetBtnStart = 0;
    }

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
        renderSetupScreen();
        delay(100);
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

    // Check sleep mode
    if (sleepEnabled && ntpSynced) {
        struct tm timeinfo;
        if (getLocalTime(&timeinfo)) {
            int h = timeinfo.tm_hour;
            bool shouldSleep;
            if (sleepStartHour <= sleepEndHour) {
                // e.g. 8-17 (sleep during the day)
                shouldSleep = (h >= sleepStartHour && h < sleepEndHour);
            } else {
                // e.g. 22-6 (sleep overnight, typical)
                shouldSleep = (h >= sleepStartHour || h < sleepEndHour);
            }
            if (shouldSleep && !displaySleeping) {
                displaySleeping = true;
                matrix->clearScreen();
                Serial.println("[Sleep] Display off");
            } else if (!shouldSleep && displaySleeping) {
                displaySleeping = false;
                lastFetchTime = 0; // Trigger immediate refresh on wake
                Serial.println("[Sleep] Display on");
            }
        }
    } else if (!sleepEnabled && displaySleeping) {
        displaySleeping = false;
        lastFetchTime = 0;
    }

    // Skip fetch and render while sleeping
    if (displaySleeping) {
        delay(1000);
        return;
    }

    // Fetch departures periodically
    if (now - lastFetchTime >= BVG_REFRESH_INTERVAL || lastFetchTime == 0) {
        if (WiFi.status() == WL_CONNECTED && ntpSynced) {
            fetchDepartures();
        }
        lastFetchTime = now;
    }

    // Scroll display
    if (now - lastScrollTime >= SCROLL_SPEED) {
        renderDisplay();
        lastScrollTime = now;
    }

    delay(10);
}

// ===== Matrix Setup =====
void setupMatrix() {
    HUB75_I2S_CFG mxconfig(PANEL_WIDTH, PANEL_HEIGHT, PANELS_NUMBER);
    
    mxconfig.gpio.r1 = R1_PIN;
    mxconfig.gpio.g1 = G1_PIN;
    mxconfig.gpio.b1 = B1_PIN;
    mxconfig.gpio.r2 = R2_PIN;
    mxconfig.gpio.g2 = G2_PIN;
    mxconfig.gpio.b2 = B2_PIN;
    mxconfig.gpio.a = A_PIN;
    mxconfig.gpio.b = B_PIN;
    mxconfig.gpio.c = C_PIN;
    mxconfig.gpio.d = D_PIN;
    mxconfig.gpio.e = E_PIN;
    mxconfig.gpio.lat = LAT_PIN;
    mxconfig.gpio.oe = OE_PIN;
    mxconfig.gpio.clk = CLK_PIN;

    mxconfig.clkphase = false;
    mxconfig.driver = HUB75_I2S_CFG::FM6126A;

    matrix = new MatrixPanel_I2S_DMA(mxconfig);
    matrix->begin();
    matrix->setBrightness8(80);  // Default, overridden after loadSettings()
    matrix->clearScreen();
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
        delay(500);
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

// Repeated wrong passwords are slowed down: after AUTH_MAX_FAILURES in a row
// every attempt is refused for AUTH_LOCKOUT_MS, so guessing over the network
// is limited to a handful of tries per minute.
#define AUTH_MAX_FAILURES 5
#define AUTH_LOCKOUT_MS 30000
int authFailures = 0;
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
        if (request->hasHeader("Authorization") && ++authFailures >= AUTH_MAX_FAILURES) {
            authFailures = 0;
            authLockedUntil = millis() + AUTH_LOCKOUT_MS;
            if (authLockedUntil == 0) authLockedUntil = 1;
        }
        request->requestAuthentication();
        return false;
    }
    authFailures = 0;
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

// ===== Web Server =====
void setupWebServer() {
    // Serve the configuration page
    server.on("/", HTTP_GET, [](AsyncWebServerRequest* request) {
        if (!checkAuth(request)) return;
        // Served straight from flash — no heap copy per request
        request->send(200, "text/html", PORTAL_HTML_START, portalHtmlLength());
    });

    // Captive portal detection endpoints
    server.on("/generate_204", HTTP_GET, [](AsyncWebServerRequest* request) {
        request->redirect(portalUrl());
    });
    server.on("/hotspot-detect.html", HTTP_GET, [](AsyncWebServerRequest* request) {
        request->redirect(portalUrl());
    });
    server.on("/fwlink", HTTP_GET, [](AsyncWebServerRequest* request) {
        request->redirect(portalUrl());
    });

    // API: Get current status
    server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest* request) {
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
        doc["free_heap"] = ESP.getFreeHeap();
        // Diagnostics
        doc["firmware"] = FW_VERSION;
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
        }

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: Save WiFi credentials
    server.on("/api/wifi", HTTP_POST, [](AsyncWebServerRequest* request) {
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

    // API: Search BVG stations (proxied so the browser doesn't need CORS).
    // The actual HTTPS call happens in loop(); the client polls /api/job.
    server.on("/api/stations/search", HTTP_GET, [](AsyncWebServerRequest* request) {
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

    // API: Poll the result of the queued network job
    server.on("/api/job", HTTP_GET, [](AsyncWebServerRequest* request) {
        if (!checkAuth(request)) return;
        if (jobFinished) {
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
    server.on("/api/stations", HTTP_POST, [](AsyncWebServerRequest* request) {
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

    // Settings GET
    server.on("/api/settings", HTTP_GET, [](AsyncWebServerRequest* request) {
        if (!checkAuth(request)) return;
        JsonDocument doc;
        doc["dep_count"] = depCountSetting;
        doc["scroll_enabled"] = scrollEnabled;
        doc["scroll_speed"] = scrollSpeedSetting;
        doc["sleep_enabled"] = sleepEnabled;
        doc["sleep_start"] = sleepStartHour;
        doc["sleep_end"] = sleepEndHour;
        doc["brightness"] = brightnessSetting;
        doc["brightness_max"] = MAX_BRIGHTNESS;
        doc["api_host"] = apiHost;
        doc["filter_suburban"] = filters.suburban;
        doc["filter_subway"] = filters.subway;
        doc["filter_tram"] = filters.tram;
        doc["filter_bus"] = filters.bus;
        doc["filter_ferry"] = filters.ferry;
        doc["filter_express"] = filters.express;
        doc["filter_regional"] = filters.regional;
        doc["auth_enabled"] = authEnabled;
        // Never echo the password back, even to an already-authenticated caller.
        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // Settings POST
    server.on("/api/settings", HTTP_POST, [](AsyncWebServerRequest* request) {
        if (!guardWrite(request)) return;
        bool changed = false;
        if (request->hasParam("dep_count", true)) {
            int val = request->getParam("dep_count", true)->value().toInt();
            if (val >= 1 && val <= 15) {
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
        if (request->hasParam("sleep_start", true)) {
            int val = request->getParam("sleep_start", true)->value().toInt();
            if (val >= 0 && val <= 23) {
                sleepStartHour = val;
                changed = true;
            }
        }
        if (request->hasParam("sleep_end", true)) {
            int val = request->getParam("sleep_end", true)->value().toInt();
            if (val >= 0 && val <= 23) {
                sleepEndHour = val;
                changed = true;
            }
        }
        if (request->hasParam("brightness", true)) {
            int val = request->getParam("brightness", true)->value().toInt();
            if (val >= MIN_BRIGHTNESS && val <= 255) {
                // Values above the limit (an older portal page, a script) are
                // capped rather than refused.
                brightnessSetting = min(val, MAX_BRIGHTNESS);
                matrix->setBrightness8(brightnessSetting);
                changed = true;
            }
        }
        if (request->hasParam("api_host", true)) {
            String val = request->getParam("api_host", true)->value();
            // Only allow known safe hosts
            if (val == "v6.bvg.transport.rest" || val == "v6.vbb.transport.rest") {
                apiHost = val;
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
        if (changed) {
            saveSettings();
            request->send(200, "application/json", "{\"ok\":true}");
        } else {
            request->send(400, "application/json", "{\"ok\":false,\"msg\":\"No valid params\"}");
        }
    });

    // API: Factory reset
    server.on("/api/factory-reset", HTTP_POST, [](AsyncWebServerRequest* request) {
        if (!guardWrite(request)) return;
        request->send(200, "application/json", "{\"ok\":true,\"msg\":\"Factory reset. Rebooting...\"}");
        pendingFactoryReset = true;
        pendingRebootAt = millis() + REBOOT_DELAY;
    });

    // API: Check for firmware update (GitHub releases).
    // Queued like the station search — the client polls /api/job for the result.
    server.on("/api/firmware/check", HTTP_GET, [](AsyncWebServerRequest* request) {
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

    // API: OTA update from URL (GitHub release asset)
    server.on("/api/firmware/update", HTTP_POST, [](AsyncWebServerRequest* request) {
        if (!guardWrite(request)) return;
        if (!request->hasParam("url", true)) {
            request->send(400, "application/json", "{\"error\":\"Missing url param\"}");
            return;
        }
        String url = request->getParam("url", true)->value();
        // Only this project's own release downloads. "Anything on github.com"
        // would include a release of any repository anyone cares to create.
        if (!url.startsWith(FW_DOWNLOAD_PREFIX) || url.indexOf("..") >= 0 || url.length() > 300) {
            request->send(400, "application/json", "{\"error\":\"URL must be a release download of this project\"}");
            return;
        }

        request->send(200, "application/json", "{\"ok\":true,\"msg\":\"Starting OTA update...\"}");

        // Perform OTA in a delayed task to allow response to be sent
        static String otaUrl;
        otaUrl = url;
        xTaskCreatePinnedToCore([](void* param) {
            delay(500); // Let HTTP response finish
            HTTPClient http;
            http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
            http.begin(otaUrl);
            http.setTimeout(30000);
            http.addHeader("User-Agent", "ESP32-Abfahrtsmonitor");
            int httpCode = http.GET();

            if (httpCode != 200) {
                Serial.printf("[OTA] Download failed, HTTP %d\n", httpCode);
                http.end();
                vTaskDelete(NULL);
                return;
            }

            int contentLength = http.getSize();
            if (contentLength <= 0) {
                Serial.println("[OTA] Invalid content length");
                http.end();
                vTaskDelete(NULL);
                return;
            }

            WiFiClient* stream = http.getStreamPtr();

            // Validate the ESP32 firmware magic byte. peek() returns -1 while
            // the socket buffer is still empty, so wait for the first byte
            // instead of rejecting a perfectly good image.
            unsigned long waitStart = millis();
            while (stream->available() < 1 && millis() - waitStart < 10000) {
                delay(10);
            }
            if (stream->peek() != 0xE9) {
                Serial.println("[OTA] Invalid firmware (bad magic byte)");
                http.end();
                vTaskDelete(NULL);
                return;
            }

            if (!Update.begin(contentLength)) {
                Serial.printf("[OTA] Not enough space: %d\n", contentLength);
                http.end();
                vTaskDelete(NULL);
                return;
            }

            Serial.printf("[OTA] Starting update, %d bytes\n", contentLength);
            size_t written = Update.writeStream(*stream);
            if (written == (size_t)contentLength) {
                Serial.println("[OTA] Written successfully");
            } else {
                Serial.printf("[OTA] Written only %d/%d\n", written, contentLength);
            }

            if (Update.end()) {
                if (Update.isFinished()) {
                    Serial.println("[OTA] Update success! Rebooting...");
                    delay(500);
                    ESP.restart();
                } else {
                    Serial.println("[OTA] Update not finished");
                }
            } else {
                Serial.printf("[OTA] Update error: %s\n", Update.errorString());
            }

            http.end();
            vTaskDelete(NULL);
        }, "ota_task", 8192, NULL, 1, NULL, 0);
    });

    // API: Manual firmware upload
    server.on("/api/firmware/upload", HTTP_POST,
        // Response handler (called after upload completes)
        [](AsyncWebServerRequest* request) {
            // If auth failed, the upload handler below already sent 401 via
            // guardWrite() — sending a second response
            // to the same request is unsafe, so just stop here.
            if (!otaUploadAuthorized) return;
            if (Update.hasError()) {
                request->send(500, "application/json", "{\"ok\":false,\"msg\":\"" + String(Update.errorString()) + "\"}");
            } else {
                request->send(200, "application/json", "{\"ok\":true,\"msg\":\"Update successful! Rebooting...\"}");
                // Restart from loop(), after the response has been flushed —
                // never delay() or restart inside the network task.
                pendingRebootAt = millis() + REBOOT_DELAY;
            }
        },
        // Upload handler (called for each chunk)
        [](AsyncWebServerRequest* request, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
            if (index == 0) {
                // Checked once per upload, before a single byte is written to
                // flash — never trust a later chunk just because index==0 passed.
                otaUploadAuthorized = guardWrite(request);
                if (!otaUploadAuthorized) return;

                Serial.printf("[OTA] Upload start: %s\n", filename.c_str());
                // Validate magic byte
                if (len > 0 && data[0] != 0xE9) {
                    Serial.println("[OTA] Invalid firmware file");
                    Update.abort();
                    return;
                }
                if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
                    Serial.printf("[OTA] Begin failed: %s\n", Update.errorString());
                    return;
                }
            }
            if (!otaUploadAuthorized) return;
            if (Update.isRunning()) {
                if (Update.write(data, len) != len) {
                    Serial.printf("[OTA] Write failed: %s\n", Update.errorString());
                }
            }
            if (final) {
                if (Update.end(true)) {
                    Serial.printf("[OTA] Upload complete: %u bytes\n", index + len);
                } else {
                    Serial.printf("[OTA] Upload end failed: %s\n", Update.errorString());
                }
            }
        }
    );

    // API: Get firmware version
    server.on("/api/firmware/version", HTTP_GET, [](AsyncWebServerRequest* request) {
        if (!checkAuth(request)) return;
        request->send(200, "application/json", "{\"version\":\"" + String(FW_VERSION) + "\"}");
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
        }
        return;
    }

    switch (jobType) {
        case JOB_STATION_SEARCH: runStationSearch(); break;
        case JOB_FIRMWARE_CHECK: runFirmwareCheck(); break;
        default: break;
    }
    jobFinishedAt = millis();
    jobFinished = true;
}

void runStationSearch() {
    if (WiFi.status() != WL_CONNECTED) {
        jobHttpCode = 503;
        jobResult = "null";
        return;
    }

    HTTPClient http;
    String url = "https://" + apiHost + "/locations?query=" + urlEncode(jobParam) +
                 "&results=5&stops=true&addresses=false&poi=false&pretty=false";
    http.begin(url);
    http.setTimeout(8000);
    jobHttpCode = http.GET();

    if (jobHttpCode == 200) {
        // Keep only the fields the portal needs — the raw response carries a
        // lot of geo/product data that would waste both heap and bandwidth.
        JsonDocument filter;
        JsonObject item = filter.add<JsonObject>();
        item["id"] = true;
        item["name"] = true;
        item["type"] = true;

        JsonDocument doc;
        DeserializationError err = deserializeJson(doc, http.getStream(),
                                                  DeserializationOption::Filter(filter));
        if (err) {
            jobHttpCode = 500;
            jobResult = "null";
        } else {
            serializeJson(doc, jobResult);
        }
    } else {
        jobResult = "null";
    }
    http.end();
}

void runFirmwareCheck() {
    if (WiFi.status() != WL_CONNECTED) {
        jobHttpCode = 503;
        jobResult = "null";
        return;
    }

    HTTPClient http;
    http.begin(GITHUB_RELEASE_URL);
    http.setTimeout(10000);
    http.addHeader("User-Agent", "ESP32-Abfahrtsmonitor");
    int code = http.GET();
    if (code != 200) {
        jobHttpCode = 502;
        jobResult = "null";
        http.end();
        return;
    }

    // The GitHub release payload is tens of kilobytes; filter it down while
    // streaming so it never has to fit in RAM as a String.
    JsonDocument filter;
    filter["tag_name"] = true;
    filter["name"] = true;
    filter["body"] = true;
    JsonObject asset = filter["assets"].add<JsonObject>();
    asset["name"] = true;
    asset["browser_download_url"] = true;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(),
                                              DeserializationOption::Filter(filter));
    http.end();

    if (err) {
        jobHttpCode = 500;
        jobResult = "null";
        return;
    }

    String tagName = doc["tag_name"] | "";
    String downloadUrl = "";
    for (JsonObject a : doc["assets"].as<JsonArray>()) {
        String assetName = a["name"].as<String>();
        if (assetName == FW_ASSET_NAME) {
            downloadUrl = a["browser_download_url"].as<String>();
            break;
        }
    }

    JsonDocument resp;
    resp["current_version"] = FW_VERSION;
    resp["latest_version"] = tagName;
    resp["release_name"] = doc["name"] | tagName;
    resp["release_notes"] = doc["body"] | "";
    resp["download_url"] = downloadUrl;
    resp["update_available"] =
        (tagName != "" && tagName != "v" + String(FW_VERSION) && tagName != String(FW_VERSION));

    jobHttpCode = 200;
    serializeJson(resp, jobResult);
}

// ===== BVG API =====
void fetchDepartures() {
    if (WiFi.status() != WL_CONNECTED || stationCount == 0) return;

    // Keep the previous departures on screen until at least one station has
    // answered. Clearing up front meant a single failed poll blanked the panel.
    bool anySuccess = false;

    for (int s = 0; s < stationCount; s++) {
        String url = "https://" + apiHost + "/stops/" + urlEncode(stations[s].id) +
                     "/departures?duration=" + String(BVG_DEPARTURE_DURATION + stations[s].walkTime) +
                     "&results=" + String(depCountSetting) + "&pretty=false&language=de" +
                     filterQueryParams();

        HTTPClient http;
        http.begin(url);
        http.setTimeout(10000);
        int httpCode = http.GET();

        if (httpCode == 200) {
            if (!anySuccess) {
                departureCount = 0;
                anySuccess = true;
            }
            int countBefore = departureCount;
            parseDeparturesAppend(http.getStream());

            // Filter this station's departures by its walk time
            if (stations[s].walkTime > 0) {
                int writeIdx = countBefore;
                for (int i = countBefore; i < departureCount; i++) {
                    if (departures[i].minutesUntil >= stations[s].walkTime) {
                        if (writeIdx != i) departures[writeIdx] = departures[i];
                        writeIdx++;
                    }
                }
                departureCount = writeIdx;
            }
            Serial.println("Station " + stations[s].name + ": OK (" + String(departureCount - countBefore) + " deps)");
        } else if (httpCode == 429) {
            Serial.println("Rate limited for " + stations[s].name + ", skipping remaining");
            http.end();
            break; // Don't hammer the API
        } else {
            Serial.println("API error for " + stations[s].name + ": " + String(httpCode));
        }
        http.end();
        esp_task_wdt_reset();  // multi-station polls can approach the WDT window

        // Small delay between multi-station fetches to avoid rate limiting
        if (s < stationCount - 1) delay(200);
    }

    if (!anySuccess) {
        Serial.println("All stations failed — keeping previous departures");
        return;
    }

    // Sort merged departures by minutesUntil
    sortDepartures();
    scrollOffset = 0;
    lastSuccessfulFetch = millis();
    Serial.println("Total merged departures: " + String(departureCount));
}

void parseDeparturesAppend(Stream& stream) {
    // Parse straight from the socket and keep only the fields that get drawn.
    // The full response for several stations is far larger than the free heap,
    // so buffering it into a String could fail outright.
    JsonDocument filter;
    JsonObject dep = filter["departures"].add<JsonObject>();
    dep["direction"] = true;
    dep["when"] = true;
    dep["plannedWhen"] = true;
    dep["cancelled"] = true;
    dep["delay"] = true;
    dep["line"]["name"] = true;
    dep["line"]["product"] = true;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, stream, DeserializationOption::Filter(filter));
    if (err) {
        Serial.println("JSON parse error: " + String(err.c_str()));
        return;
    }

    JsonArray deps = doc["departures"].as<JsonArray>();
    if (deps.isNull()) return;

    for (JsonObject d : deps) {
        if (departureCount >= BVG_MAX_DEPARTURES) break;

        Departure& out = departures[departureCount];
        out.lineName = d["line"]["name"].as<String>();
        out.direction = d["direction"].as<String>();
        out.product = d["line"]["product"].as<String>();
        out.cancelled = d["cancelled"] | false;
        out.delaySeconds = d["delay"] | 0;

        // Calculate minutes until departure
        const char* whenStr = d["when"] | (const char*)nullptr;
        if (!whenStr) whenStr = d["plannedWhen"] | (const char*)nullptr;

        // The offset in the string is authoritative; see core::parseIso8601
        // for why this does not go through mktime().
        out.minutesUntil = -1;
        int64_t depEpoch = 0;
        if (whenStr && core::parseIso8601(whenStr, &depEpoch)) {
            out.minutesUntil = core::minutesUntil(depEpoch, (int64_t)time(nullptr));
        }

        departureCount++;
    }
}

// Sort departures by minutesUntil (ascending)
void sortDepartures() {
    for (int i = 0; i < departureCount - 1; i++) {
        for (int j = i + 1; j < departureCount; j++) {
            if (departures[j].minutesUntil < departures[i].minutesUntil) {
                Departure tmp = departures[i];
                departures[i] = departures[j];
                departures[j] = tmp;
            }
        }
    }
    // Trim to max
    if (departureCount > BVG_MAX_DEPARTURES) {
        departureCount = BVG_MAX_DEPARTURES;
    }
}

// ===== Display Rendering =====
void renderDisplay() {
    matrix->clearScreen();

    if (departureCount == 0) {
        renderTextCentered("Warte auf Daten...", matrix->color565(255, 204, 0));
        return;
    }

    // Stale data warning: blinking dot in top-right corner
    bool dataStale = (lastSuccessfulFetch > 0 && millis() - lastSuccessfulFetch > STALE_DATA_THRESHOLD);
    if (dataStale) {
        // Blink a red dot every 500ms
        if ((millis() / 500) % 2 == 0) {
            matrix->fillRect(MATRIX_WIDTH - 3, 0, 3, 3, matrix->color565(255, 0, 0));
        }
    }

    // Render up to DISPLAY_ROWS departures
    int rowHeight = 10;

    if (!scrollEnabled) {
        // Static mode: show first 3 departures only
        for (int i = 0; i < DISPLAY_ROWS && i < departureCount; i++) {
            renderDepartureRow(departures[i], i * rowHeight + 1);
        }
    } else {
        // Scroll mode
        for (int i = 0; i < DISPLAY_ROWS && i < departureCount; i++) {
            int depIdx = (scrollOffset + i) % departureCount;
            renderDepartureRow(departures[depIdx], i * rowHeight + 1);
        }

        // Advance scroll based on scrollSpeedSetting
        static int frameCount = 0;
        frameCount++;
        int framesPerScroll = scrollSpeedSetting / SCROLL_SPEED;
        if (frameCount >= framesPerScroll && departureCount > DISPLAY_ROWS) {
            scrollOffset = (scrollOffset + 1) % departureCount;
            frameCount = 0;
        }
    }
}

void renderDepartureRow(const Departure& dep, int y) {
    uint16_t lineColor = getLineColor(dep.product, dep.lineName);
    uint16_t white = matrix->color565(255, 255, 255);
    uint16_t yellow = matrix->color565(255, 204, 0);
    uint16_t red = matrix->color565(255, 0, 0);
    uint16_t green = matrix->color565(0, 255, 0);

    // Line badge background
    int badgeWidth = measureString(dep.lineName.c_str()) + 3;
    matrix->fillRect(0, y, badgeWidth, 8, lineColor);

    // Line name
    uint16_t textColor = white;
    drawString(matrix, dep.lineName.c_str(), 1, y + 1, textColor);

    // Time
    String timeStr;
    uint16_t timeColor;
    if (dep.cancelled) {
        timeStr = "X";
        timeColor = red;
    } else if (dep.minutesUntil <= 0) {
        timeStr = "jetzt";
        timeColor = green;
    } else if (dep.minutesUntil < 60) {
        timeStr = String(dep.minutesUntil) + "'";
        timeColor = (dep.delaySeconds > 120) ? red : yellow;
    } else {
        timeStr = String(dep.minutesUntil / 60) + "h";
        timeColor = yellow;
    }

    int timeX = MATRIX_WIDTH - measureString(timeStr.c_str()) - 1;
    drawString(matrix, timeStr.c_str(), timeX, y + 1, timeColor);

    // Direction fills whatever is left between badge and time. Sized from the
    // actual gap rather than a fixed 14 characters, and truncated on glyph
    // boundaries so a multi-byte character is never cut in half.
    int destX = badgeWidth + 2;
    int available = timeX - destX - 2;
    int maxGlyphs = available / FONT_CHAR_ADVANCE;
    uint16_t destColor = dep.cancelled ? matrix->color565(100, 100, 100) : white;
    drawString(matrix, truncateUtf8(dep.direction, maxGlyphs).c_str(), destX, y + 1, destColor);
}

void renderTextCentered(const char* text, uint16_t color) {
    int w = measureString(text);
    int x = (MATRIX_WIDTH - w) / 2;
    int y = (MATRIX_HEIGHT - 7) / 2;
    drawString(matrix, text, x, y, color);
}

void renderSetupScreen() {
    static unsigned long lastBlink = 0;
    static bool showIP = true;
    
    matrix->clearScreen();
    
    uint16_t yellow = matrix->color565(255, 204, 0);
    uint16_t cyan = matrix->color565(0, 200, 255);
    
    drawString(matrix, "Abfahrtsmonitor", 26, 2, yellow);
    
    if (millis() - lastBlink > 2000) {
        showIP = !showIP;
        lastBlink = millis();
    }
    
    if (showIP) {
        String ip = WiFi.softAPIP().toString();
        drawString(matrix, ip.c_str(), 10, 14, cyan);
    } else {
        drawString(matrix, "WiFi: Abfahrtsmonitor", 2, 14, cyan);
    }
    
    drawString(matrix, "Setup via Browser", 5, 24, matrix->color565(150, 150, 150));
}

// ===== Line Colors =====
uint16_t getLineColor(const String& product, const String& lineName) {
    String name = lineName;
    name.toLowerCase();
    
    // Specific U-Bahn colors
    if (name == "u1") return matrix->color565(125, 173, 76);
    if (name == "u2") return matrix->color565(218, 66, 30);
    if (name == "u3") return matrix->color565(0, 122, 91);
    if (name == "u4") return matrix->color565(240, 215, 34);
    if (name == "u5") return matrix->color565(126, 83, 48);
    if (name == "u6") return matrix->color565(140, 109, 171);
    if (name == "u7") return matrix->color565(82, 141, 186);
    if (name == "u8") return matrix->color565(34, 79, 134);
    if (name == "u9") return matrix->color565(243, 121, 29);
    
    // Specific S-Bahn colors
    if (name == "s1") return matrix->color565(222, 77, 164);
    if (name == "s2" || name == "s25" || name == "s26") return matrix->color565(0, 95, 39);
    if (name == "s3") return matrix->color565(0, 96, 170);
    if (name == "s41") return matrix->color565(162, 59, 30);
    if (name == "s42") return matrix->color565(194, 106, 55);
    if (name == "s5") return matrix->color565(255, 89, 0);
    if (name == "s7" || name == "s75") return matrix->color565(119, 96, 176);
    if (name == "s8" || name == "s85") return matrix->color565(85, 168, 34);
    if (name == "s9") return matrix->color565(139, 28, 98);
    
    // Generic product colors
    if (product == "suburban") return matrix->color565(0, 141, 79);
    if (product == "subway") return matrix->color565(0, 96, 170);
    if (product == "tram") return matrix->color565(190, 20, 20);
    if (product == "bus") return matrix->color565(155, 39, 144);
    if (product == "ferry") return matrix->color565(0, 137, 180);
    if (product == "express") return matrix->color565(100, 100, 100);
    if (product == "regional") return matrix->color565(227, 6, 19);
    
    return matrix->color565(255, 204, 0); // default yellow
}

// ===== Settings Persistence =====
void loadSettings() {
    prefs.begin(PREFS_NAMESPACE, true);
    wifiSSID = prefs.getString("ssid", "");
    wifiPassword = prefs.getString("pass", "");
    stationCount = prefs.getInt("stCount", 0);
    
    depCountSetting = prefs.getInt("depCount", 6);
    scrollEnabled = prefs.getBool("scrollOn", false);
    scrollSpeedSetting = prefs.getInt("scrollSpd", 3000);
    sleepEnabled = prefs.getBool("sleepOn", false);
    sleepStartHour = prefs.getInt("sleepStart", 22);
    sleepEndHour = prefs.getInt("sleepEnd", 6);
    // Clamped on load too: a value saved by firmware without the limit must
    // not keep drawing more current than the power path is rated for.
    brightnessSetting = constrain(prefs.getInt("brightness", 80), MIN_BRIGHTNESS, MAX_BRIGHTNESS);
    apiHost = prefs.getString("apiHost", BVG_API_HOST_DEFAULT);

    filters.suburban = prefs.getBool("fSuburban", true);
    filters.subway   = prefs.getBool("fSubway", true);
    filters.tram     = prefs.getBool("fTram", true);
    filters.bus      = prefs.getBool("fBus", true);
    filters.ferry    = prefs.getBool("fFerry", true);
    filters.express  = prefs.getBool("fExpress", true);
    filters.regional = prefs.getBool("fRegional", true);

    authEnabled = prefs.getBool("authOn", false);
    authPassword = prefs.getString("authPass", "");

    for (int i = 0; i < stationCount && i < MAX_STATIONS; i++) {
        stations[i].id = prefs.getString(("st_id_" + String(i)).c_str(), "");
        stations[i].name = prefs.getString(("st_nm_" + String(i)).c_str(), "");
        stations[i].walkTime = prefs.getInt(("st_wt_" + String(i)).c_str(), 0);
    }
    prefs.end();
    
    Serial.println("Loaded " + String(stationCount) + " stations, SSID: " + wifiSSID);
}

void saveSettings() {
    prefs.begin(PREFS_NAMESPACE, false);
    prefs.putString("ssid", wifiSSID);
    prefs.putString("pass", wifiPassword);
    prefs.putInt("stCount", stationCount);
    prefs.putInt("depCount", depCountSetting);
    prefs.putBool("scrollOn", scrollEnabled);
    prefs.putInt("scrollSpd", scrollSpeedSetting);
    prefs.putBool("sleepOn", sleepEnabled);
    prefs.putInt("sleepStart", sleepStartHour);
    prefs.putInt("sleepEnd", sleepEndHour);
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

    for (int i = 0; i < stationCount; i++) {
        prefs.putString(("st_id_" + String(i)).c_str(), stations[i].id);
        prefs.putString(("st_nm_" + String(i)).c_str(), stations[i].name);
        prefs.putInt(("st_wt_" + String(i)).c_str(), stations[i].walkTime);
    }
    prefs.end();
}

void factoryReset() {
    Serial.println("[RESET] Factory reset triggered!");
    matrix->clearScreen();
    renderTextCentered("RESET...", matrix->color565(255, 0, 0));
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

// ===== Utility =====
String urlEncode(const String& str) {
    String encoded = "";
    for (unsigned int i = 0; i < str.length(); i++) {
        char c = str[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            encoded += c;
        } else {
            char buf[4];
            snprintf(buf, sizeof(buf), "%%%02X", (unsigned char)c);
            encoded += buf;
        }
    }
    return encoded;
}
