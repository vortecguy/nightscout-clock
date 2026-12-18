// Glucose graph on the left, then the value and the trend arrow, with age dots under them. With a
// Nightscout source, boluses and carbs are marked on the graph, and a short screen shows insulin on board;
// a faint line along the top marks the time since the pump's data last arrived, when it stopped.
#ifndef BGDISPLAYFACEGRAPHARROW_H
#define BGDISPLAYFACEGRAPHARROW_H

#include "BGDisplayFaceGraphBase.h"
#include "BGDisplayFaceTextBase.h"
#include "BGDisplayFaceWithAge.h"
#include "Treatments.h"

class BGDisplayFaceGraphArrow : public BGDisplayFaceGraphBase,
                                public BGDisplayFaceTextBase,
                                public BGDisplayFaceWithAge {
public:
    void showReadings(const GlucoseReadings& readings, bool dataIsOld = false) const override;
    // Redraws every second while the IOB screen can come up, so it shows and goes on time.
    bool needsFrequentRefresh() const override;
    unsigned long getFrequentRefreshIntervalMs() const override { return 1000; }

private:
    void showTreatments(
        const TreatmentBuffer& treatments, int16_t graphWidth, uint16_t minutesToShow) const;
    void showPumpLost(int16_t graphWidth, uint16_t minutesToShow) const;
    // Whether the IOB screen comes up: it is on and the source reads treatments.
    bool showsIobScreen() const;
    void showIobScreen() const;
};

#endif  // BGDISPLAYFACEGRAPHARROW_H
