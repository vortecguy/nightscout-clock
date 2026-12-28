#include "BGDisplayFaceGraphArrow.h"

#include <Arduino.h>

#include "BGSourceManager.h"
#include "ServerManager.h"
#include "globals.h"

namespace {

// The arrow is 5 columns wide at the right edge, with one blank column before it.
const int16_t ARROW_X = MATRIX_WIDTH - 5;
// The value is printed right-aligned to this cursor position. Every glyph's advance includes one blank
// column, so the value's last lit column is ARROW_X - 2 and ARROW_X - 1 stays blank.
const int16_t VALUE_RIGHT = ARROW_X;
// Readings come every 5 minutes; a column narrower than that would leave gaps in the graph.
const uint16_t MIN_MINUTES_PER_COLUMN = 5;

// RGB565: boluses and IOB #4DA6FF, automatic boluses #2F6FB0, carbs #FFA040.
const uint16_t COLOR_INSULIN = 0x4D3F;
const uint16_t COLOR_INSULIN_AUTO = 0x2B76;
const uint16_t COLOR_CARBS = 0xFD08;
// #100000: a very dark red, just lit on the black screen, reading as a warning without competing with
// the glucose line. In a dark room it is raised only as far as the LEDs need to show it (dimmestVisible).
const uint16_t COLOR_PUMP_LOST = 0x1000;

// When the pump's data last arrived. A test build (-DPUMP_LINE_TEST_MINUTES=<n>) pretends it is always
// n minutes old, to see the pump line on the clock.
int64_t lastPumpEpoch() {
#ifdef PUMP_LINE_TEST_MINUTES
    return static_cast<int64_t>(time(NULL)) - PUMP_LINE_TEST_MINUTES * 60;
#else
    return static_cast<int64_t>(bgSourceManager.getPumpEpoch());
#endif
}

PumpLink currentPumpLink() { return pumpLink(lastPumpEpoch(), time(NULL)); }

}  // namespace

bool BGDisplayFaceGraphArrow::needsFrequentRefresh() const { return showsIobScreen(); }

bool BGDisplayFaceGraphArrow::showsIobScreen() const {
    return SettingsManager.settings.face_graph_arrow.iob_screen && bgSourceManager.readsTreatments();
}

// The time in white on the left, so the clock stays a clock, and insulin on board in blue on the right:
// "2.3U", "0.0U" included. "--" in the old-data color when the treatments could not be read in the
// last 15 minutes, so a failing request shows instead of a stale or missing figure. In the old-data
// color too while the pump's data is not reaching the source: the figure is the last one it worked out.
void BGDisplayFaceGraphArrow::showIobScreen() const {
    tm timeinfo = ServerManager.getTimezonedTime();
    if (SettingsManager.settings.time_format == TIME_FORMAT::HOURS_12) {
        timeinfo.tm_hour = timeinfo.tm_hour % 12 == 0 ? 12 : timeinfo.tm_hour % 12;
    }
    char hour[3], minute[3];
    snprintf(hour, sizeof hour, "%02d", timeinfo.tm_hour);
    snprintf(minute, sizeof minute, "%02d", timeinfo.tm_min);
    DisplayManager.setFont(FONT_TYPE::MEDIUM);
    DisplayManager.setTextColor(COLOR_WHITE);
    // Hours in columns 0-6, the colon in 8, minutes in 10-16.
    DisplayManager.printText(0, 6, hour, TEXT_ALIGNMENT::LEFT, 2);
    DisplayManager.drawPixel(8, 2, COLOR_WHITE);
    DisplayManager.drawPixel(8, 4, COLOR_WHITE);
    DisplayManager.printText(10, 6, minute, TEXT_ALIGNMENT::LEFT, 2);

    // The source's own figure (Gluroo's, a loop's), so the clock agrees with it; worked out from the
    // boluses only when the source gives none.
    const TreatmentBuffer* treatments = bgSourceManager.getTreatments();
    int iob = bgSourceManager.getSourceIobCenti();
    if (iob < 0 && treatments) {
        iob = iobCenti(*treatments, time(NULL), SettingsManager.settings.face_graph_arrow.insulin_hours * 60);
    }
    String text = "--";
    uint16_t color = getDataOldColor();
    if (iob >= 0) {
        char value[8];
        formatIob(iob, value, sizeof value);
        text = value;
        // From 10 units the value needs the unit's columns.
        if (iob < 995) {
            text += "U";
        }
        color = currentPumpLink() == PumpLink::LOST ? getDataOldColor() : COLOR_INSULIN;
    }
    // In a dark room the gray would not light at all and the screen would show only the time.
    color = visibleAt(color, DisplayManager.getBrightness());
    DisplayManager.setTextColor(color);
    // Right-aligned to the edge: every glyph's advance includes one blank column after it.
    DisplayManager.printText(MATRIX_WIDTH + 1, 6, text.c_str(), TEXT_ALIGNMENT::RIGHT, 1);
}

void BGDisplayFaceGraphArrow::showReadings(const GlucoseReadings& readings, bool dataIsOld) const {
    if (showsIobScreen() && iobScreenPhase(millis())) {
        showIobScreen();
        return;
    }

    const GlucoseReading lastReading = readings.back();
    const String printableReading = getPrintableReading(lastReading.sgv);

    DisplayManager.setFont(FONT_TYPE::MEDIUM);
    const int16_t textWidth = DisplayManager.getTextWidth(printableReading.c_str(), 2);
    const int16_t valueX = VALUE_RIGHT - textWidth;
    // One blank column between the graph and the value.
    const int16_t graphWidth = valueX - 1;

    if (graphWidth > 0) {
        uint16_t minutesToShow = SettingsManager.settings.face_graph_arrow.span_hours * 60;
        if (minutesToShow < graphWidth * MIN_MINUTES_PER_COLUMN) {
            minutesToShow = graphWidth * MIN_MINUTES_PER_COLUMN;
        }
        // The markers go first, so the glucose line draws over them where they meet.
        if (bgSourceManager.readsTreatments() && currentPumpLink() == PumpLink::LOST) {
            showPumpLost(graphWidth, minutesToShow);
        }
        const TreatmentBuffer* treatments = bgSourceManager.getTreatments();
        if (treatments && SettingsManager.settings.face_graph_arrow.treatments) {
            showTreatments(*treatments, graphWidth, minutesToShow);
        }
        showGraph(0, graphWidth, minutesToShow, readings);
    }

    showReading(lastReading, VALUE_RIGHT, 6, TEXT_ALIGNMENT::RIGHT, FONT_TYPE::MEDIUM, dataIsOld);
    showTrendArrow(lastReading, ARROW_X, 1, dataIsOld);
    // Age dots on the bottom row, under the value and the arrow.
    drawTimerBlocks(lastReading, MATRIX_WIDTH - graphWidth, graphWidth, 7);
}

// Boluses hang from the top row, carbs rise from the bottom row, in the column of the time given.
void BGDisplayFaceGraphArrow::showTreatments(
    const TreatmentBuffer& treatments, int16_t graphWidth, uint16_t minutesToShow) const {
    const int64_t secondsPerColumn = (minutesToShow * 60) / graphWidth;
    const int64_t now = time(NULL);
    for (size_t i = 0; i < treatments.size(); i++) {
        const Treatment& t = treatments[i];
        const int column = graphColumnForAge(now - t.epoch, secondsPerColumn, graphWidth);
        if (column < 0) {
            continue;
        }
        const uint8_t x = graphWidth - 1 - column;
        const uint16_t bolusColor = t.automatic ? COLOR_INSULIN_AUTO : COLOR_INSULIN;
        for (int row = 0; row < bolusMarkerRows(t); row++) {
            DisplayManager.drawPixel(x, row, bolusColor);
        }
        for (int row = 0; row < carbMarkerRows(t); row++) {
            DisplayManager.drawPixel(x, MATRIX_HEIGHT - 1 - row, COLOR_CARBS);
        }
    }
}

// While the pump's data is not reaching the source, a faint line along the top row from the last
// pump data to now; across the whole graph when that is older than the graph shows.
void BGDisplayFaceGraphArrow::showPumpLost(int16_t graphWidth, uint16_t minutesToShow) const {
    const int64_t secondsPerColumn = (minutesToShow * 60) / graphWidth;
    const int64_t age = time(NULL) - lastPumpEpoch();
    const int column = graphColumnForAge(age, secondsPerColumn, graphWidth);
    // The column holding the last pump data stays dark; the line starts after it.
    const int16_t firstX = column < 0 ? 0 : graphWidth - column;
    // Faint by design, but never so faint that a dark room hides it.
    const uint16_t color = dimmestVisible(COLOR_PUMP_LOST, DisplayManager.getBrightness());
    for (int16_t x = firstX; x < graphWidth; x++) {
        DisplayManager.drawPixel(x, 0, color);
    }
}
