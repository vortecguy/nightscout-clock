#ifndef BGSOURCENIGHTSCOUT_H
#define BGSOURCENIGHTSCOUT_H

#include <LCBUrl.h>

#include "BGSource.h"

class BGSourceNightscout : public BGSource {
public:
    bool readsTreatments() const override;
private:
    void updateReadings(String baseUrl, String apiKey, bool simplifiedApi, GlucoseReadings& readings);
    std::list<GlucoseReading> retrieveReadings(
        String baseUrl, String apiKey, bool simplifiedApi, unsigned long long lastReadingEpoch,
        unsigned long long readingToEpoch, int numberOfvalues);
    void updateReadings(GlucoseReadings& readings) override;
    LCBUrl prepareUrl(
        String baseUrl, unsigned long long readingSinceEpoch, unsigned long long readingToEpoch,
        int numberOfvalues, bool simplifiedApi);
    int initiateCall(LCBUrl url, bool ssl, String apiKey);
    // Reads the last 6 hours of boluses and carbs into `treatments`, for the Graph, value and arrow
    // face. Keeps the previous list when the request fails.
    void updateTreatments(String baseUrl, String apiKey);
    unsigned long long lastTreatmentsAttemptEpoch = 0;
    // Asks for the newest Temp Basal on its own, for when the treatments read has none: they are
    // the newest 40 records, so a pump's basals drop out of them after a few hours away.
    void updatePumpEpoch(String baseUrl, String apiKey);
    unsigned long long lastPumpQueryEpoch = 0;
    // Reads the source's own insulin on board from its latest device status: Gluroo's, or the one a
    // Loop, OpenAPS/AAPS or pump uploader posts. Keeps the previous value when the request fails.
    void updateSourceIob(String baseUrl, String apiKey);
};

#endif  // BGSOURCENIGHTSCOUT_H
