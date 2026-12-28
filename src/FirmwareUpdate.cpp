#include "FirmwareUpdate.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>

#include "AutoUpdatePlan.h"
#include "BGSourceManager.h"
#include "DisplayManager.h"
#include "FirmwareImage.h"
#include "ServerManager.h"
#include "UpdatePage.h"
#include "UpdateRootCA.h"
#include "globals.h"

// Where the update page looks for the newest release: latest.json and the update files.
#ifndef UPDATE_FEED_URL
#define UPDATE_FEED_URL "https://vortecguy.github.io/nightscout-clock/firmware/"
#endif

// Arduino confirms a new version as soon as it starts unless this says it will do so itself.
extern "C" bool verifyRollbackLater() { return true; }

namespace FirmwareUpdate {

namespace {

// A new version on trial has this long to read glucose before the clock goes back to the previous one.
#ifndef UPDATE_TRIAL_SECONDS
#define UPDATE_TRIAL_SECONDS 600
#endif
constexpr unsigned long TRIAL_MS = UPDATE_TRIAL_SECONDS * 1000UL;
// And it must run at least this long, so one that crashes soon after its first reading goes back too.
constexpr unsigned long TRIAL_MIN_MS = 2UL * 60UL * 1000UL;

// One upload at a time; these belong to it. Written from the web server's task.
volatile bool writing = false;
volatile int percent = 0;
size_t expectedSize = 0;
String uploadError;
MarkerScanner marker;
// When the finished upload's answer went out; the main loop restarts a moment later.
volatile unsigned long restartAtMs = 0;
// When the upload last sent data. A connection that breaks off never reaches the final handler, so
// without this the clock would stay "updating", its data sources paused, until restarted.
volatile unsigned long lastUploadDataMs = 0;
volatile bool uploading = false;  // an upload from the page, not an automatic download
constexpr unsigned long UPLOAD_IDLE_MS = 30UL * 1000UL;

// ---------- automatic updates ----------
// Kept in NVS rather than config.json, so saving the settings page, which doesn't know them, leaves
// them as they are.
Preferences prefs;
bool autoEnabled = false;
int8_t autoHour = 12;
uint32_t triedBuild = 0;  // the newest build an automatic update installed
AutoUpdateSchedule schedule;
volatile bool checkRequested = false;
// The last check, for /api/firmware.
String lastResult;
String lastDetail;
uint32_t lastLatest = 0;
time_t lastCheckEpoch = 0;

void loadAutoPrefs() {
    static bool loaded = false;
    if (loaded) {
        return;
    }
    loaded = true;
    prefs.begin("fwupdate", false);
    autoEnabled = prefs.getBool("auto", false);
    autoHour = prefs.getChar("hour", 12);
    triedBuild = prefs.getUInt("tried", 0);
}

bool onTrial() {
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

// The previous update was undone: the other slot holds a version the bootloader or the trial rejected.
bool lastUpdateFailed() {
    const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
    esp_ota_img_states_t state;
    return other != nullptr && esp_ota_get_state_partition(other, &state) == ESP_OK &&
           (state == ESP_OTA_IMG_INVALID || state == ESP_OTA_IMG_ABORTED);
}

void fail(const String& message) {
    if (uploadError.isEmpty()) {
        uploadError = message;
    }
    if (Update.isRunning()) {
        Update.abort();
    }
    writing = false;
}

void handleUpload(
    AsyncWebServerRequest* request, const String& filename, size_t index, uint8_t* data, size_t len,
    bool final, const std::function<bool(AsyncWebServerRequest*)>& allowed) {
    if (index == 0) {
        uploadError = "";
        marker = MarkerScanner();
        percent = 0;
        if (!allowed(request)) {
            uploadError = "unauthorized";
            return;
        }
        if (writing || restartAtMs != 0) {
            uploadError = "Another update is already running.";
            return;
        }
        const ImageCheck check = checkImageStart(data, len);
        if (check != ImageCheck::OK) {
            uploadError = imageCheckMessage(check);
            return;
        }
        const AsyncWebParameter* size = request->getParam("size");
        expectedSize = size ? strtoul(size->value().c_str(), nullptr, 10) : 0;
        const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
        if (slot == nullptr) {
            uploadError = "This clock's flash has no second program slot. Install by USB once first.";
            return;
        }
        if (expectedSize == 0 || expectedSize > slot->size) {
            uploadError = expectedSize == 0 ? "The upload did not say its size."
                                            : "The file is larger than the clock's program slot.";
            return;
        }
        if (!Update.begin(expectedSize, U_FLASH)) {
            uploadError = String("Could not start the update: ") + Update.errorString();
            return;
        }
        const AsyncWebParameter* md5 = request->getParam("md5");
        if (md5 && md5->value().length() == 32) {
            Update.setMD5(md5->value().c_str());
        }
        lastUploadDataMs = millis();
        writing = true;
        uploading = true;
        DEBUG_PRINTF("Update: writing %u bytes to %s\n", expectedSize, slot->label);
    }
    if (!writing) {
        return;
    }
    lastUploadDataMs = millis();
    marker.feed(data, len);
    if (Update.write(data, len) != len) {
        fail(String("Writing failed: ") + Update.errorString());
        return;
    }
    percent = expectedSize ? static_cast<int>((Update.progress() * 100ULL) / expectedSize) : 0;
    if (final) {
        if (!marker.found()) {
            fail("This firmware is not for the Nightscout Clock.");
            return;
        }
        if (!Update.end()) {
            fail(String("The firmware did not check out: ") + Update.errorString());
            return;
        }
        writing = false;
        percent = 100;
    }
}

void report(const char* result, const String& detail, uint32_t latest) {
    lastResult = result;
    lastDetail = detail;
    lastLatest = latest;
    lastCheckEpoch = time(nullptr);
    DEBUG_PRINTF("Auto update: %s %s\n", result, detail.c_str());
}

// A GET on the feed: TLS checked against ISRG Root X1 for https, plain for an http test feed.
// `client` must outlive `http`'s use of it.
bool beginGet(HTTPClient& http, WiFiClientSecure& secure, WiFiClient& plain, const String& url) {
    http.setTimeout(15000);
    http.useHTTP10(true);  // no chunked encoding: the body is read straight from the connection
    if (url.startsWith("https://")) {
        secure.setCACert(UPDATE_ROOT_CA);
        return http.begin(secure, url);
    }
    return http.begin(plain, url);
}

// Checks the feed and, when there is a build to install, restarts to install it early in the next
// start (`atStart` false), or downloads and installs it now (`atStart` true, from
// installPendingAtStart). A running clock lacks the memory to download over TLS reliably: the
// connection takes about 45 KB and bursts of WiFi frames up to 28 KB more, so the download stalled.
void checkAndInstall(bool atStart) {
    const String feed = UPDATE_FEED_URL;
    JsonDocument latest;
    {
        WiFiClientSecure secure;
        WiFiClient plain;
        HTTPClient http;
        if (!beginGet(http, secure, plain, feed + "latest.json")) {
            report("feed_error", "bad feed address", 0);
            return;
        }
        const int code = http.GET();
        if (code != HTTP_CODE_OK) {
            report("feed_error", "HTTP " + String(code), 0);
            http.end();
            return;
        }
        const DeserializationError error = deserializeJson(latest, http.getStream());
        http.end();
        if (error) {
            report("feed_error", String("latest.json: ") + error.c_str(), 0);
            return;
        }
    }
    const uint32_t build = latest["build"] | 0;
    const String file = latest["file"] | "";
    const size_t size = latest["size"] | 0;
    const String md5 = latest["md5"] | "";
    switch (decideAutoUpdate(build, FIRMWARE_BUILD, triedBuild, lastUpdateFailed())) {
        case AutoUpdateDecision::UP_TO_DATE:
            report("up_to_date", "", build);
            return;
        case AutoUpdateDecision::SKIP_ROLLED_BACK:
            report("skipped", "build " + String(build) + " went back after an automatic update", build);
            return;
        case AutoUpdateDecision::INSTALL:
            break;
    }
    const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
    if (slot == nullptr || file.isEmpty() || file.indexOf('/') >= 0 || size == 0 || size > slot->size ||
        md5.length() != 32) {
        report("feed_error", "latest.json does not describe a file this clock can take", build);
        return;
    }
    if (!atStart) {
        prefs.putUInt("pending", build);
        report("restarting", "to install build " + String(build), build);
        showProgress(0);
        delay(300);
        ESP.restart();
    }

    if (!Update.begin(size, U_FLASH)) {
        report("download_error", String("could not start: ") + Update.errorString(), build);
        return;
    }
    Update.setMD5(md5.c_str());
    writing = true;
    MarkerScanner found;
    static uint8_t buf[1024];
    uint8_t head[48];
    size_t done = 0;
    int shown = -1;
    String error;
    // A stalled download picks up where it stopped on a new connection (an HTTP range request). Each
    // connection frees its TLS memory when it ends, which a stall short of memory needs.
    constexpr int MAX_CONNECTIONS = 8;
    String history;  // per connection: its HTTP code and the bytes it brought, for the report
    for (int connection = 1; done < size && error.isEmpty(); connection++) {
        if (connection > MAX_CONNECTIONS) {
            error = "the download kept stopping, at " + String(done) + " bytes (" + history +
                    "; largest free block " + String(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)) + ")";
            break;
        }
        if (connection > 1) {
            DEBUG_PRINTF("Auto update: resuming at %u bytes\n", done);
            delay(1000);
        }
        WiFiClientSecure secure;
        WiFiClient plain;
        HTTPClient http;
        if (!beginGet(http, secure, plain, feed + file)) {
            error = "bad file address";
            break;
        }
        if (done > 0) {
            http.addHeader("Range", "bytes=" + String(done) + "-");
        }
        const int code = http.GET();
        history += (history.isEmpty() ? "" : " ") + String(code);
        if (code != (done == 0 ? HTTP_CODE_OK : HTTP_CODE_PARTIAL_CONTENT)) {
            http.end();
            continue;
        }
        const size_t startedAt = done;
        if (http.getSize() != static_cast<int>(size - done)) {
            error = "size " + String(http.getSize()) + ", expected " + String(size - done);
            http.end();
            break;
        }
        WiFiClient* stream = http.getStreamPtr();
        unsigned long lastData = millis();
        while (done < size) {
            const size_t want = size - done < sizeof buf ? size - done : sizeof buf;
            const size_t n = stream->available() ? stream->readBytes(buf, want) : 0;
            if (n == 0) {
                if (!stream->connected() || millis() - lastData > 10000) {
                    break;  // try a new connection
                }
                delay(2);
                continue;
            }
            lastData = millis();
            if (done < sizeof head) {
                memcpy(head + done, buf, n < sizeof head - done ? n : sizeof head - done);
                if (done + n >= sizeof head && checkImageStart(head, sizeof head) != ImageCheck::OK) {
                    error = imageCheckMessage(checkImageStart(head, sizeof head));
                    break;
                }
            }
            found.feed(buf, n);
            if (Update.write(buf, n) != n) {
                error = String("writing failed: ") + Update.errorString();
                break;
            }
            done += n;
            percent = static_cast<int>((done * 100ULL) / size);
            if (percent / 5 != shown) {
                shown = percent / 5;
                showProgress(percent);
            }
        }
        history += ":" + String(done - startedAt);
        http.end();
    }
    if (error.isEmpty() && !found.found()) {
        error = "not firmware for this clock";
    }
    if (error.isEmpty() && !Update.end()) {
        error = String("it did not check out: ") + Update.errorString();
    }
    if (!error.isEmpty()) {
        if (Update.isRunning()) {
            Update.abort();
        }
        writing = false;
        percent = 0;
        report("download_error", error, build);
        return;
    }
    writing = false;
    // Installed: if it goes back, the clock doesn't install this build again by itself.
    triedBuild = build;
    prefs.putUInt("tried", build);
    report("installed", "build " + String(build), build);
    DEBUG_PRINTLN("Auto update: restarting into the new firmware");
    delay(500);
    ESP.restart();
}

void autoTick() {
    loadAutoPrefs();
    if (!checkRequested && !autoEnabled) {
        return;
    }
    // Not while an upload is written, a restart is coming, a new version is on trial, or offline.
    if (writing || restartAtMs != 0 || onTrial() || !WiFi.isConnected() || time(nullptr) < 1700000000) {
        return;
    }
    const tm local = ServerManager.getTimezonedTime();
    const bool asked = checkRequested;
    checkRequested = false;
    if (schedule.due(autoEnabled, autoHour, millis(), local.tm_hour, local.tm_yday, asked)) {
        checkAndInstall(false);
    }
}

volatile bool startInstalling = false;

}  // namespace

void installPendingAtStart() {
    loadAutoPrefs();
    const uint32_t pending = prefs.getUInt("pending", 0);
    if (pending == 0) {
        return;
    }
    // Cleared first, so an install that crashes the clock isn't tried at every start.
    prefs.remove("pending");
    if (!WiFi.isConnected()) {
        report("download_error", "no WiFi when the clock started", pending);
        return;
    }
    startInstalling = true;
    showProgress(0);
    // The certificate check needs the date.
    for (int i = 0; i < 60 && time(nullptr) < 1700000000; i++) {
        delay(250);
    }
    if (time(nullptr) < 1700000000) {
        report("download_error", "the clock had no time to check the certificate with", pending);
    } else {
        checkAndInstall(true);
    }
    // Still here, so it didn't install. This start doesn't check again (that would restart to try
    // again, and could keep doing so); the daily check does.
    schedule.checkedSinceStart = true;
    startInstalling = false;
}

void showProgress(int percent) {
    DisplayManager.clearMatrix();
    DisplayManager.setTextColor(COLOR_WHITE);
    DisplayManager.printText(0, 6, ("UPD " + String(percent) + "%").c_str(), TEXT_ALIGNMENT::CENTER, 2);
    DisplayManager.update();
}

void registerRoutes(AsyncWebServer* ws, std::function<bool(AsyncWebServerRequest*)> allowed) {
    loadAutoPrefs();  // here, at start-up, so the web server's task never opens NVS first
    ws->on("/update", HTTP_GET, [](AsyncWebServerRequest* request) {
        request->send(200, "text/html", UPDATE_PAGE_HTML);
    });

    ws->on("/api/firmware", HTTP_GET, [](AsyncWebServerRequest* request) {
        request->send(200, "application/json", statusJson());
    });

    // Automatic updates: ?enabled=0|1&hour=-1..23 sets them; ?check=1 checks the feed now.
    ws->on("/api/firmware/auto", HTTP_POST, [allowed](AsyncWebServerRequest* request) {
        if (!allowed(request)) {
            request->send(401, "application/json", "{\"status\": \"unauthorized\"}");
            return;
        }
        loadAutoPrefs();
        if (const AsyncWebParameter* p = request->getParam("enabled")) {
            autoEnabled = p->value() == "1";
            prefs.putBool("auto", autoEnabled);
        }
        if (const AsyncWebParameter* p = request->getParam("hour")) {
            const long hour = p->value().toInt();
            if (hour >= -1 && hour <= 23) {
                autoHour = static_cast<int8_t>(hour);
                prefs.putChar("hour", autoHour);
            }
        }
        if (request->getParam("check")) {
            checkRequested = true;
        }
        request->send(200, "application/json", statusJson());
    });

    ws->on(
        "/api/update", HTTP_POST,
        [allowed](AsyncWebServerRequest* request) {
            if (uploadError == "unauthorized" || !allowed(request)) {
                request->send(401, "application/json", "{\"status\": \"unauthorized\"}");
                return;
            }
            if (!uploadError.isEmpty() || writing || Update.isRunning()) {
                String message = uploadError.isEmpty() ? String("The upload ended early.") : uploadError;
                if (Update.isRunning()) {
                    Update.abort();
                }
                writing = false;
                message.replace("\"", "'");
                request->send(400, "application/json", "{\"status\": \"error\", \"message\": \"" + message + "\"}");
                return;
            }
            if (percent != 100) {
                request->send(400, "application/json", "{\"status\": \"error\", \"message\": \"No file arrived.\"}");
                return;
            }
            request->send(200, "application/json", "{\"status\": \"ok\"}");
            restartAtMs = millis();
        },
        [allowed](AsyncWebServerRequest* request, const String& filename, size_t index, uint8_t* data,
                  size_t len, bool final) { handleUpload(request, filename, index, data, len, final, allowed); });
}

void tick() {
    // The time of the last data first, then now: the other way round, data arriving in between
    // (the web server runs in its own task) made now earlier than it, and the difference wrapped
    // round to days, so every upload from the page was abandoned.
    const unsigned long lastDataMs = lastUploadDataMs;
    if (uploading && writing && millis() - lastDataMs > UPLOAD_IDLE_MS) {
        DEBUG_PRINTLN("Update: the upload stopped sending; abandoning it");
        if (Update.isRunning()) {
            Update.abort();
        }
        uploadError = "The upload stopped before the end.";
        writing = false;
        uploading = false;
        percent = 0;
    }
    if (!writing) {
        uploading = false;
    }
    autoTick();
    if (restartAtMs != 0 && millis() - restartAtMs > 1500) {
        DEBUG_PRINTLN("Update: restarting into the new firmware");
        delay(100);
        ESP.restart();
    }
    static bool decided = false;
    if (decided || !onTrial()) {
        return;
    }
    const unsigned long up = millis();
    // UPDATE_TEST_NO_CONFIRM: a test build that never keeps itself, to try the rollback.
#ifndef UPDATE_TEST_NO_CONFIRM
    if (up >= TRIAL_MIN_MS && !bgSourceManager.getGlucoseData().empty()) {
#else
    if (false) {
#endif
        DEBUG_PRINTLN("Update: glucose read, keeping this version");
        esp_ota_mark_app_valid_cancel_rollback();
        decided = true;
    } else if (up >= TRIAL_MS && !writing) {
        DEBUG_PRINTLN("Update: no glucose read on trial, going back to the previous version");
        delay(100);
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
}

bool busy() { return writing; }

int progress() { return percent; }

String statusJson() {
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
    String json = "{\"version\": \"" VERSION "\", \"build\": ";
    json += String(FIRMWARE_BUILD);
    json += ", \"slot\": \"";
    json += running ? running->label : "?";
    json += "\", \"trial\": ";
    json += onTrial() ? "true" : "false";
    json += ", \"lastUpdateFailed\": ";
    json += lastUpdateFailed() ? "true" : "false";
    json += ", \"maxSize\": ";
    json += String(other ? other->size : 0);
    json += ", \"feed\": \"" UPDATE_FEED_URL "\"";
    loadAutoPrefs();
    json += ", \"auto\": {\"enabled\": ";
    json += autoEnabled ? "true" : "false";
    json += ", \"hour\": " + String(autoHour);
    json += ", \"checking\": ";
    json += checkRequested ? "true" : "false";
    if (writing || startInstalling) {
        json += ", \"installing\": " + String(percent);
    }
    if (lastCheckEpoch != 0) {
        String detail = lastDetail;
        detail.replace("\"", "'");
        json += ", \"result\": \"" + lastResult + "\", \"detail\": \"" + detail + "\"";
        json += ", \"latest\": " + String(lastLatest);
        json += ", \"checkedSecondsAgo\": " + String((long)(time(nullptr) - lastCheckEpoch));
    }
    json += "}}";
    return json;
}

}  // namespace FirmwareUpdate
