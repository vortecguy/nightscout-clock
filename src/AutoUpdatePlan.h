// When the clock checks this fork's feed for new firmware by itself, and what it does with the answer.
// No Arduino dependencies, so the host tests use it. The work itself is in FirmwareUpdate.cpp.
#ifndef AUTOUPDATEPLAN_H
#define AUTOUPDATEPLAN_H

#include <cstdint>

// The first check waits this long after starting, so the glucose readings come first.
constexpr unsigned long AUTO_UPDATE_START_DELAY_MS = 90UL * 1000UL;

struct AutoUpdateSchedule {
    bool checkedSinceStart = false;
    int checkedDay = -1;  // day of the year of the last daily check

    // Whether to check now: once after starting, then once a day during `hour` (local time; -1 for
    // after starting only). `checkNow` is a check asked for from the update page.
    bool due(bool enabled, int hour, unsigned long uptimeMs, int localHour, int dayOfYear, bool checkNow) {
        if (checkNow) {
            checkedSinceStart = true;
            if (hour >= 0 && localHour == hour) {
                checkedDay = dayOfYear;
            }
            return true;
        }
        if (!enabled || uptimeMs < AUTO_UPDATE_START_DELAY_MS) {
            return false;
        }
        const bool inHour = hour >= 0 && localHour == hour;
        if (inHour && dayOfYear != checkedDay) {
            checkedDay = dayOfYear;
            checkedSinceStart = true;
            return true;
        }
        if (!checkedSinceStart) {
            checkedSinceStart = true;
            if (inHour) {
                checkedDay = dayOfYear;
            }
            return true;
        }
        return false;
    }
};

enum class AutoUpdateDecision {
    UP_TO_DATE,
    INSTALL,
    // An automatic update installed this build before and the clock went back from it (the other
    // slot is marked failed). It is not tried again; a newer build is, and so is this one when the
    // clock was moved to an older build by hand rather than by going back.
    SKIP_ROLLED_BACK,
};

inline AutoUpdateDecision decideAutoUpdate(
    uint32_t latestBuild, uint32_t runningBuild, uint32_t triedBuild, bool wentBack) {
    if (latestBuild <= runningBuild) {
        return AutoUpdateDecision::UP_TO_DATE;
    }
    if (latestBuild == triedBuild && wentBack) {
        return AutoUpdateDecision::SKIP_ROLLED_BACK;
    }
    return AutoUpdateDecision::INSTALL;
}

#endif  // AUTOUPDATEPLAN_H
