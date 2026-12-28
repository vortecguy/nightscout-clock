// Tests the treatment list, insulin on board, and where the treatments land on the graph.

#include <cassert>
#include <cstdio>
#include <cstring>

#include "Treatments.h"

static Treatment bolus(int64_t epoch, int centi, bool automatic = false) {
    Treatment t;
    t.epoch = epoch;
    t.insulinCenti = static_cast<uint16_t>(centi);
    t.automatic = automatic;
    return t;
}

static Treatment carbs(int64_t epoch, int grams) {
    Treatment t;
    t.epoch = epoch;
    t.carbs = static_cast<uint16_t>(grams);
    return t;
}

static void keepsTimeOrderAndReplacesSameKind() {
    TreatmentBuffer b;
    b.add(bolus(200, 100));
    b.add(carbs(100, 30));
    b.add(bolus(150, 50));
    assert(b.size() == 3);
    assert(b[0].epoch == 100 && b[1].epoch == 150 && b[2].epoch == 200);
    // Same time, same kind: replaced. Same time, other kind: kept beside it.
    b.add(bolus(200, 300));
    b.add(carbs(200, 10));
    assert(b.size() == 4);
    int bolusAt200 = 0;
    for (size_t i = 0; i < b.size(); i++) {
        if (b[i].epoch == 200 && b[i].insulinCenti) {
            bolusAt200 = b[i].insulinCenti;
        }
    }
    assert(bolusAt200 == 300);
    // Nothing in it: ignored.
    b.add(Treatment{});
    assert(b.size() == 4);
}

static void dropsTheOldestWhenFull() {
    TreatmentBuffer b;
    for (size_t i = 0; i < MAX_TREATMENTS; i++) {
        b.add(bolus(1000 + static_cast<int64_t>(i), 100));
    }
    b.add(bolus(5000, 100));
    assert(b.size() == MAX_TREATMENTS);
    assert(b[0].epoch == 1001);
    assert(b[MAX_TREATMENTS - 1].epoch == 5000);
    // Older than everything kept: not added.
    b.add(bolus(10, 100));
    assert(b[0].epoch == 1001);
}

static void insulinCurve() {
    assert(insulinRemaining(0, 300) == 1.0f);
    assert(insulinRemaining(300, 300) == 0.0f);
    const float atPeak = insulinRemaining(75, 300);
    assert(atPeak > 0.6f && atPeak < 0.9f);
    // Only goes down.
    float last = 1.0f;
    for (int m = 5; m < 300; m += 5) {
        const float r = insulinRemaining(static_cast<float>(m), 300);
        assert(r <= last);
        last = r;
    }
}

static void insulinOnBoard() {
    TreatmentBuffer b;
    const int64_t now = 100000;
    b.add(bolus(now - 60 * 60, 400));      // 4 u an hour ago
    b.add(bolus(now - 6 * 60 * 60, 500));  // gone after 5 hours
    b.add(bolus(now + 600, 200));          // in the future: not counted
    b.add(carbs(now - 30 * 60, 40));
    const int iob = iobCenti(b, now, 300);
    assert(iob > 300 && iob < 400);
    assert(iobCenti(TreatmentBuffer{}, now, 300) == 0);
}

static void formatsIob() {
    char s[8];
    formatIob(230, s, sizeof s);
    assert(strcmp(s, "2.3") == 0);
    formatIob(234, s, sizeof s);
    assert(strcmp(s, "2.3") == 0);
    formatIob(235, s, sizeof s);
    assert(strcmp(s, "2.4") == 0);
    formatIob(4, s, sizeof s);
    assert(strcmp(s, "0.0") == 0);
    formatIob(123456, s, sizeof s);
    assert(strcmp(s, "99.9") == 0);
}

static void parsesIsoTimes() {
    assert(parseIsoTime("1970-01-01T00:00:00Z") == 0);
    assert(parseIsoTime("2026-11-30T05:12:00.000Z") == 1796015520);
    assert(parseIsoTime("2026-11-30T05:12:00Z") == 1796015520);
    assert(parseIsoTime("2026-11-30T00:12:00-05:00") == 1796015520);
    assert(parseIsoTime("2026-11-30T06:12:00+0100") == 1796015520);
    assert(parseIsoTime("not a time") == 0);
    assert(parseIsoTime(nullptr) == 0);
}

static void markerSizes() {
    assert(bolusMarkerRows(bolus(0, 150)) == 1);
    assert(bolusMarkerRows(bolus(0, 450)) == 2);
    assert(bolusMarkerRows(bolus(0, 620)) == 3);
    assert(bolusMarkerRows(bolus(0, 900, true)) == 1);
    assert(bolusMarkerRows(carbs(0, 30)) == 0);
    assert(carbMarkerRows(carbs(0, 15)) == 1);
    assert(carbMarkerRows(carbs(0, 45)) == 2);
    assert(carbMarkerRows(carbs(0, 60)) == 3);
    assert(carbMarkerRows(bolus(0, 100)) == 0);
}

static void graphColumns() {
    // 14 columns of 600 s: column i holds ages over i * 600 and up to (i + 1) * 600.
    assert(graphColumnForAge(0, 600, 14) == 0);
    assert(graphColumnForAge(1, 600, 14) == 0);
    assert(graphColumnForAge(600, 600, 14) == 0);
    assert(graphColumnForAge(601, 600, 14) == 1);
    assert(graphColumnForAge(14 * 600, 600, 14) == 13);
    assert(graphColumnForAge(14 * 600 + 1, 600, 14) == -1);
    assert(graphColumnForAge(-5, 600, 14) == -1);
    assert(graphColumnForAge(10, 0, 14) == -1);
}

static void iobScreenTiming() {
    assert(!iobScreenPhase(0));
    assert(!iobScreenPhase(11999));
    assert(iobScreenPhase(12000));
    assert(iobScreenPhase(14999));
    assert(!iobScreenPhase(15000));
}

static void pumpLinkStates() {
    const int64_t now = 1800000000;
    assert(pumpLink(0, now) == PumpLink::NONE);
    assert(pumpLink(now, now) == PumpLink::CONNECTED);
    assert(pumpLink(now - 32 * 60, now) == PumpLink::CONNECTED);
    assert(pumpLink(now - 45 * 60, now) == PumpLink::CONNECTED);
    assert(pumpLink(now - 45 * 60 - 1, now) == PumpLink::LOST);
    assert(pumpLink(now - 86 * 60, now) == PumpLink::LOST);
    assert(pumpLink(now - 24 * 3600, now) == PumpLink::LOST);
    assert(pumpLink(now - 24 * 3600 - 1, now) == PumpLink::NONE);
}

static void dimColorsStayVisible() {
    assert(fullStrength(0) == 0);
    assert(fullStrength(0xFFFF) == 0xFFFF);
    assert(fullStrength(0xA514) == 0xFFFF);  // gray -> white
    assert(fullStrength(0x4000) == 0xF800);  // #400000 -> #F80000, the same red at full strength
    assert(fullStrength(0x0089) == 0x01DF);  // #001048 -> #0070F8, a dark blue keeps its hue
    assert(fullStrength(0x001F) == 0x001F);
    // The pump line: unchanged where it lights, raised only as far as needed where it would not.
    assert(dimmestVisible(0x1000, 90) == 0x1000);   // 16 of 255 shows from brightness 47
    assert(dimmestVisible(0x1000, 47) == 0x1000);
    assert(dimmestVisible(0x1000, 15) == 0x3000);   // needs 48
    assert(dimmestVisible(0x1000, 8) == 0x5800);    // needs 86
    assert(dimmestVisible(0x1000, 6) == 0x7000);    // needs 110: red 112, where 128 was seen and 96 was not
    assert(dimmestVisible(0x1000, 3) == 0xC000);    // needs 192
    assert(dimmestVisible(0x1000, 1) == 0xF800);    // needs 384: full red
    assert(dimmestVisible(0x1000, 0) == 0x1000);    // display off
    assert(dimmestVisible(0, 1) == 0);
    assert(visibleAt(0xA514, 1) == 0xFFFF);
    assert(visibleAt(0xA514, 19) == 0xFFFF);
    assert(visibleAt(0xA514, 20) == 0xA514);
}

int main() {
    pumpLinkStates();
    dimColorsStayVisible();
    keepsTimeOrderAndReplacesSameKind();
    dropsTheOldestWhenFull();
    insulinCurve();
    insulinOnBoard();
    formatsIob();
    parsesIsoTimes();
    markerSizes();
    graphColumns();
    iobScreenTiming();
    std::puts("test_treatments: all passed");
    return 0;
}
