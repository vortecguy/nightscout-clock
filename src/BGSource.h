#ifndef BGSOURCE_H
#define BGSOURCE_H

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

#include <list>

#include "DisplayManager.h"
#include "GlucoseReadingBuffer.h"
#include "ServerManager.h"
#include "Treatments.h"
#include "enums.h"
#include "globals.h"

#define BG_BACKFILL_SECONDS \
    3 * 60 * 60 + 1  // 3 hours one second (to overcome the "after last reading" read)

struct GlucoseReading {
public:
    int sgv;
    BG_TREND trend;
    unsigned long long epoch;

    int getSecondsAgo() const { return time(NULL) - epoch; }

    bool isEmpty() const { return sgv == 0 && trend == BG_TREND::NONE && epoch == 0; }

    String toString() const {
        return String(sgv) + "," + ::toString(trend) + "," + String(epoch) + "(" +
               String(getSecondsAgo()) + ")";
    }
};

// Three hours of one-minute readings are 181, plus room for readings that arrive a little early.
// The data source and the display each keep one, 3 KB each.
using GlucoseReadings = GlucoseReadingBuffer<GlucoseReading, 192>;

class BGSource {
public:
    virtual void setup();
    virtual void tick();
    virtual bool hasNewData(unsigned long long epochToCompare);
    virtual const GlucoseReadings& getGlucoseData() const;
    virtual String getStatus() const { return status; }
    // Boluses and carbs, for sources that have them; null when the source has none, or its last
    // successful update is too old to trust for insulin on board.
    const TreatmentBuffer* getTreatments() const;
    // Whether this source reads treatments with the current settings (Nightscout, full API).
    virtual bool readsTreatments() const { return false; }
    // The last treatments request, for /api/status: "not_read", "ok", "http_<code>" or "invalid_response".
    String getTreatmentsStatus() const { return treatmentsStatus; }
    // The source's own insulin on board in units x 100, or -1 when it gives none or the last one is
    // over 15 minutes old.
    int getSourceIobCenti() const;
    // When the source last had pump data (its newest Temp Basal or bolus), 0 for none seen; see pumpLink().
    unsigned long long getPumpEpoch() const { return pumpEpoch; }

protected:
    HTTPClient* client;
    WiFiClientSecure* wifiSecureClient;
    unsigned long long lastCallAttemptEpoch = 0;
    // millis() since the due request has waited for the web server, 0 while not waiting; see WebQuiet.h.
    unsigned long fetchDueSinceMs = 0;
    bool firstConnectionSuccess = false;
    GlucoseReadings glucoseReadings;
    TreatmentBuffer treatments;
    int sourceIobCenti = -1;
    unsigned long long sourceIobEpoch = 0;
    unsigned long long pumpEpoch = 0;
    // When the treatments were last read successfully; 0 for never.
    unsigned long long treatmentsEpoch = 0;
    String treatmentsStatus = "not_read";
    // Requests the readings newer than the newest in `readings` and adds them.
    virtual void updateReadings(GlucoseReadings& readings) = 0;
    BG_TREND parseDirection(String directionInput);
    void handleFailedAttempt();
    // With DEBUG_MEMORY, logs the WiFi signal and free memory around each request, so a log tells
    // a weak signal apart from memory too fragmented for the TLS handshake.
    void logNetworkAndMemoryStats(const char* stage, const char* request) const;
    String status = "not_initialized";
};

#endif  // BGSOURCE_H
