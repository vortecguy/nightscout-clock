#ifndef WEBQUIET_H
#define WEBQUIET_H

// The clock's web pages and a TLS connection each need a large share of the heap, and both at once
// can leave it with almost nothing. So a glucose request waits while the web server is answering,
// and the web server turns requests away while a TLS connection is open (ServerManager). Arduino-free
// for the host tests.

#include <cstdint>

// A request counts as being answered for this long after it arrived: loading the settings page is a
// burst of requests, then the page polls every 15 seconds.
constexpr uint32_t WEB_QUIET_MS = 2000;
// A glucose request waits at most this long, so a page polling the clock cannot hold it off.
constexpr uint32_t FETCH_MAX_WAIT_MS = 10000;

// Whether a glucose request that has been due since `dueSinceMs` should wait for the web server,
// whose last request arrived at `lastWebRequestMs` (0 for none). Times are millis(), wrap-safe.
// uint32_t as millis() is on the ESP32, so the host tests wrap the same way.
inline bool fetchShouldWait(uint32_t nowMs, uint32_t lastWebRequestMs, uint32_t dueSinceMs) {
    if (lastWebRequestMs == 0 || nowMs - lastWebRequestMs >= WEB_QUIET_MS) {
        return false;
    }
    return nowMs - dueSinceMs < FETCH_MAX_WAIT_MS;
}

#endif  // WEBQUIET_H
