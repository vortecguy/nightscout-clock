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

// Routes: GET /update (the page), GET /api/firmware, POST /api/update?size=<bytes>[&md5=<hex>],
// POST /api/firmware/auto?enabled=0|1&hour=-1..23&check=1.
// `allowed` says whether a request may change something (the web login, when one is set).
void registerRoutes(AsyncWebServer* ws, std::function<bool(AsyncWebServerRequest*)> allowed);

// From the main loop: confirms a version on trial once it has read glucose, rolls it back when
// it has not within the trial time, and restarts after a finished upload. With automatic updates on,
// checks the feed after starting and daily at the hour set; for a newer build it restarts and
// installs it from installPendingAtStart().
void tick();

// From setup(), with WiFi up and before the data sources start: installs the build an automatic
// update restarted for, while the most memory is free.
void installPendingAtStart();

// Whether an upload is being written; the main loop leaves the data sources alone meanwhile.
bool busy();
// Percent of the upload written, 0-100.
int progress();
// "UPD 45%" on the screen.
void showProgress(int percent);

// {"version", "build", "slot", "trial", "lastUpdateFailed", "maxSize", "feed"} for /api/firmware
// and /api/status.
String statusJson();

}  // namespace FirmwareUpdate

#endif  // FIRMWAREUPDATE_H
