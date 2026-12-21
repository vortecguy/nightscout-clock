// Host tests for AutoUpdatePlan.h: when the clock checks for new firmware, and what it installs.
#include <cassert>
#include <cstdio>

#include "AutoUpdatePlan.h"

static const unsigned long LATER = AUTO_UPDATE_START_DELAY_MS + 1;

static void scheduleAfterStart() {
    AutoUpdateSchedule s;
    assert(!s.due(false, 12, LATER, 3, 100, false));        // off
    assert(!s.due(true, 12, 1000, 3, 100, false));          // too soon after starting
    assert(s.due(true, 12, LATER, 3, 100, false));          // once after starting
    assert(!s.due(true, 12, LATER + 60000, 3, 100, false)); // not again
    assert(s.due(true, 12, LATER, 12, 100, false));         // in the daily hour
    assert(!s.due(true, 12, LATER, 12, 100, false));        // once that day
    assert(!s.due(true, 12, LATER, 13, 100, false));
    assert(s.due(true, 12, LATER, 12, 101, false));         // the next day
}

static void startInsideTheHour() {
    AutoUpdateSchedule s;
    assert(s.due(true, 12, LATER, 12, 100, false));   // the start check counts as that day's
    assert(!s.due(true, 12, LATER, 12, 100, false));
}

static void startOnly() {
    AutoUpdateSchedule s;
    assert(s.due(true, -1, LATER, 12, 100, false));
    assert(!s.due(true, -1, LATER, 12, 101, false));
}

static void askedFor() {
    AutoUpdateSchedule s;
    assert(s.due(false, 12, 0, 3, 100, true));  // even off, and right after starting
    assert(!s.due(true, 12, LATER, 3, 100, false));
}

static void decisions() {
    assert(decideAutoUpdate(2, 2, 0, false) == AutoUpdateDecision::UP_TO_DATE);
    assert(decideAutoUpdate(1, 2, 0, false) == AutoUpdateDecision::UP_TO_DATE);
    assert(decideAutoUpdate(3, 2, 0, false) == AutoUpdateDecision::INSTALL);
    assert(decideAutoUpdate(3, 2, 3, true) == AutoUpdateDecision::SKIP_ROLLED_BACK);
    assert(decideAutoUpdate(3, 2, 3, false) == AutoUpdateDecision::INSTALL);  // moved back by hand
    assert(decideAutoUpdate(3, 2, 0, true) == AutoUpdateDecision::INSTALL);   // a hand install went back
    assert(decideAutoUpdate(4, 2, 3, true) == AutoUpdateDecision::INSTALL);
}

int main() {
    scheduleAfterStart();
    startInsideTheHour();
    startOnly();
    askedFor();
    decisions();
    std::puts("test_auto_update: all passed");
    return 0;
}
