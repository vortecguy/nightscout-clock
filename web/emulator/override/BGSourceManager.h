// Replaces the firmware's BGSourceManager.h: the readings come from the page instead of a data source.
#ifndef BGSOURCEMANAGER_H
#define BGSOURCEMANAGER_H

#include <Arduino.h>

#include "BGSource.h"
#include "enums.h"

class BGSourceManager_ {
public:
    static BGSourceManager_& getInstance();
    bool hasNewData(unsigned long long epochToCompare);
    const GlucoseReadings& getGlucoseData();

    const TreatmentBuffer* getTreatments() const { return hasTreatments ? &treatments : nullptr; }
    bool readsTreatments() const { return expectsTreatments; }
    int getSourceIobCenti() const { return -1; }
    unsigned long long getPumpEpoch() const { return pumpEpoch; }

    GlucoseReadings readings;
    TreatmentBuffer treatments;
    bool hasTreatments = false;
    bool expectsTreatments = false;
    unsigned long long pumpEpoch = 0;
};

extern BGSourceManager_& bgSourceManager;

#endif
