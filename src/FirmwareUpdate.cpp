#include "FirmwareUpdate.h"

#include <Update.h>
#include <esp_ota_ops.h>

#include "BGSourceManager.h"
#include "FirmwareImage.h"
#include "UpdatePage.h"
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
        writing = true;
        DEBUG_PRINTF("Update: writing %u bytes to %s\n", expectedSize, slot->label);
    }
    if (!writing) {
        return;
    }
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

}  // namespace

void registerRoutes(AsyncWebServer* ws, std::function<bool(AsyncWebServerRequest*)> allowed) {
    ws->on("/update", HTTP_GET, [](AsyncWebServerRequest* request) {
        request->send(200, "text/html", UPDATE_PAGE_HTML);
    });

    ws->on("/api/firmware", HTTP_GET, [](AsyncWebServerRequest* request) {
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
    json += ", \"feed\": \"" UPDATE_FEED_URL "\"}";
    return json;
}

}  // namespace FirmwareUpdate
