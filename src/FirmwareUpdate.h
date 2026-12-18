// Installing new firmware over WiFi, from the clock's /update page.
//
// The flash has two program slots (partitions.csv). An upload is written into the slot that is not
// running and the clock restarts into it. A new version starts on trial: if it crashes before
// confirming itself, the bootloader goes back to the previous one, and if it has read no glucose
// within TRIAL_SECONDS, it goes back itself.
#ifndef FIRMWAREUPDATE_H
#define FIRMWAREUPDATE_H

#include <Arduino.h>
#include <ESPAsyncWebServer.h>

#include <functional>

namespace FirmwareUpdate {

// Routes: GET /update (the page), GET /api/firmware, POST /api/update?size=<bytes>[&md5=<hex>].
// `authorized` sends the 401 itself when it returns false, as ServerManager's enforceAuthentication.
void registerRoutes(AsyncWebServer* ws, std::function<bool(AsyncWebServerRequest*)> authorized);

// From the main loop: confirms a version on trial once it has read glucose, rolls it back when
// it has not within the trial time, and restarts after a finished upload.
void tick();

// Whether an upload is being written; the main loop leaves the data sources alone meanwhile.
bool busy();
// Percent of the upload written, 0-100.
int progress();

// {"version", "build", "slot", "trial", "lastUpdateFailed", "maxSize", "feed"} for /api/firmware
// and /api/status.
String statusJson();

}  // namespace FirmwareUpdate

#endif  // FIRMWAREUPDATE_H
