// Boluses and carbs from a Nightscout-compatible source (Nightscout, Gluroo), insulin on board, and
// where the Graph, value and arrow face marks them. No Arduino dependencies, so the host tests use it.
#ifndef TREATMENTS_H
#define TREATMENTS_H

#include <math.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

struct Treatment {
    int64_t epoch = 0;          // seconds, UTC
    uint16_t insulinCenti = 0;  // units x 100 (0 = none)
    uint16_t carbs = 0;         // grams (0 = none)
    bool automatic = false;     // a pump's automatic bolus
};

// Insulin on board needs up to 6 hours of history even though the graph shows at most 3.
constexpr size_t MAX_TREATMENTS = 40;
constexpr int64_t TREATMENT_SECONDS = 6 * 60 * 60;

// Oldest first. A treatment with the same time and kind as one already kept replaces it.
class TreatmentBuffer {
public:
    size_t size() const { return count_; }
    bool empty() const { return count_ == 0; }
    const Treatment& operator[](size_t i) const { return items_[i]; }

    void add(const Treatment& t) {
        if (t.insulinCenti == 0 && t.carbs == 0) {
            return;
        }
        for (size_t i = 0; i < count_; i++) {
            if (items_[i].epoch == t.epoch && (items_[i].insulinCenti > 0) == (t.insulinCenti > 0) &&
                (items_[i].carbs > 0) == (t.carbs > 0)) {
                items_[i] = t;
                return;
            }
        }
        size_t pos = count_;
        while (pos > 0 && items_[pos - 1].epoch > t.epoch) {
            pos--;
        }
        if (count_ == MAX_TREATMENTS) {
            // Full: the oldest goes, unless the new one would be the oldest.
            if (pos == 0) {
                return;
            }
            memmove(&items_[0], &items_[1], (MAX_TREATMENTS - 1) * sizeof(Treatment));
            count_--;
            pos--;
        }
        memmove(&items_[pos + 1], &items_[pos], (count_ - pos) * sizeof(Treatment));
        items_[pos] = t;
        count_++;
    }

    void clear() { count_ = 0; }

private:
    Treatment items_[MAX_TREATMENTS];
    size_t count_ = 0;
};

// Fraction of a bolus still active `minutes` after it was given, on the exponential curve Loop and
// oref use, with the activity peak at 75 minutes for rapid-acting insulin.
inline float insulinRemaining(float minutes, float durationMin, float peakMin = 75.0f) {
    if (minutes <= 0) {
        return 1.0f;
    }
    if (minutes >= durationMin) {
        return 0.0f;
    }
    // The curve needs the duration well past the peak.
    if (durationMin < 2.5f * peakMin) {
        durationMin = 2.5f * peakMin;
    }
    const float td = durationMin, tp = peakMin, t = minutes;
    const float tau = tp * (1 - tp / td) / (1 - 2 * tp / td);
    const float a = 2 * tau / td;
    const float S = 1 / (1 - a + (1 + a) * expf(-td / tau));
    const float r =
        1 - S * (1 - a) * ((t * t / (tau * td * (1 - a)) - t / tau - 1) * expf(-t / tau) + 1);
    return r < 0 ? 0 : (r > 1 ? 1 : r);
}

// Bolus insulin on board at `now`, in units x 100. Basal is not counted.
inline int iobCenti(const TreatmentBuffer& b, int64_t now, int durationMin) {
    float total = 0;
    for (size_t i = 0; i < b.size(); i++) {
        const Treatment& t = b[i];
        if (t.insulinCenti == 0 || t.epoch > now) {
            continue;
        }
        total += t.insulinCenti * insulinRemaining((now - t.epoch) / 60.0f, (float)durationMin);
    }
    return (int)lroundf(total);
}

// "2.3" for 230; one decimal, rounded. Capped at 99.9 so it fits the display.
inline void formatIob(int centi, char* out, size_t len) {
    int tenths = (centi + 5) / 10;
    if (tenths < 0) {
        tenths = 0;
    }
    if (tenths > 999) {
        tenths = 999;
    }
    snprintf(out, len, "%d.%d", tenths / 10, tenths % 10);
}

// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's algorithm).
inline int64_t daysFromCivil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

// "2026-11-30T05:12:00.000Z", "2026-11-30T05:12:00Z" or "2026-11-30T00:12:00-05:00" -> UTC seconds.
// Returns 0 when malformed.
inline int64_t parseIsoTime(const char* s) {
    if (s == nullptr || strlen(s) < 19) {
        return 0;
    }
    auto num = [](const char* p, int n) {
        int v = 0;
        for (int i = 0; i < n; i++) {
            if (p[i] < '0' || p[i] > '9') {
                return -1;
            }
            v = v * 10 + (p[i] - '0');
        }
        return v;
    };
    const int y = num(s, 4), mo = num(s + 5, 2), d = num(s + 8, 2), h = num(s + 11, 2),
              mi = num(s + 14, 2), se = num(s + 17, 2);
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || se < 0) {
        return 0;
    }
    int64_t t = daysFromCivil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + se;
    const char* p = s + 19;
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            p++;
        }
    }
    if (*p == '+' || *p == '-') {
        const int oh = num(p + 1, 2);
        const int om = p[3] == ':' ? num(p + 4, 2) : num(p + 3, 2);
        if (oh < 0 || om < 0) {
            return 0;
        }
        const int off = oh * 3600 + om * 60;
        t += *p == '+' ? -off : off;
    }
    return t;
}

// ---------- marking treatments on the graph ----------

// Rows a bolus marker hangs down from the top row: an automatic bolus is one dimmer dot, a bolus
// under 2 units 1 row, under 5 units 2 rows, else 3.
inline int bolusMarkerRows(const Treatment& t) {
    if (t.insulinCenti == 0) {
        return 0;
    }
    if (t.automatic || t.insulinCenti < 200) {
        return 1;
    }
    return t.insulinCenti < 500 ? 2 : 3;
}

// Rows a carb marker rises from the bottom row: under 20 g 1 row, under 50 g 2 rows, else 3.
inline int carbMarkerRows(const Treatment& t) {
    if (t.carbs == 0) {
        return 0;
    }
    if (t.carbs < 20) {
        return 1;
    }
    return t.carbs < 50 ? 2 : 3;
}

// The graph column, counted from the right edge, of something `ageSeconds` old, or -1 when it is
// off the graph. Matches the graph's own columns: column i holds ages over i and up to i + 1 column
// widths. Something with no age yet goes in the newest column.
inline int graphColumnForAge(int64_t ageSeconds, int64_t secondsPerColumn, int columns) {
    if (secondsPerColumn <= 0 || ageSeconds < 0) {
        return -1;
    }
    const int64_t column = ageSeconds == 0 ? 0 : (ageSeconds - 1) / secondsPerColumn;
    return column < columns ? (int)column : -1;
}

// ---------- whether the pump's data is reaching the source ----------

// A looping pump posts a Temp Basal at least every 30 minutes while its phone uploads (through
// Gluroo, measured over a day); with the phone away only the CGM's readings arrive.
constexpr int64_t PUMP_LOST_SECONDS = 45 * 60;
// After a day without one, there is taken to be no pump rather than a lost one.
constexpr int64_t PUMP_FORGET_SECONDS = 24 * 60 * 60;

enum class PumpLink { NONE, CONNECTED, LOST };

// `lastPumpEpoch` is the newest Temp Basal's or bolus's time, 0 for none seen.
inline PumpLink pumpLink(int64_t lastPumpEpoch, int64_t now) {
    if (lastPumpEpoch <= 0 || now - lastPumpEpoch > PUMP_FORGET_SECONDS) {
        return PumpLink::NONE;
    }
    return now - lastPumpEpoch > PUMP_LOST_SECONDS ? PumpLink::LOST : PumpLink::CONNECTED;
}

// Below this brightness a dim color (the gray IOB, the faint pump line) scales down to nothing on the
// LEDs, while full colors still light; measured at brightness 1 in a dark room.
constexpr uint8_t DIM_COLORS_VANISH_BELOW = 20;

// An RGB565 color raised to full strength with its hue kept, so it still lights at a low brightness:
// gray becomes white, dark red becomes red. Black stays black.
inline uint16_t fullStrength(uint16_t c) {
    const unsigned r = c >> 11, g = (c >> 5) & 0x3F, b = c & 0x1F;
    // On a 0-63 scale, so the 5-bit channels compare with the 6-bit green.
    const unsigned top = r * 2 > g ? (r * 2 > b * 2 ? r * 2 : b * 2) : (g > b * 2 ? g : b * 2);
    if (top == 0) {
        return 0;
    }
    const unsigned R = (r * 31 * 2 + top / 2) / top, G = (g * 63 + top / 2) / top, B = (b * 31 * 2 + top / 2) / top;
    return static_cast<uint16_t>(((R > 31 ? 31 : R) << 11) | ((G > 63 ? 63 : G) << 5) | (B > 31 ? 31 : B));
}

// `c` as drawn at `brightness`: itself, or at full strength where it would not light at all.
inline uint16_t visibleAt(uint16_t c, uint8_t brightness) {
    return brightness < DIM_COLORS_VANISH_BELOW ? fullStrength(c) : c;
}

// `c` as dim as it can be at `brightness` and still show: raised, hue kept, only as far as the LEDs
// need. The display scales each channel by (brightness + 1) / 256, and a channel has to come out at 3
// or more to visibly light: on the TC001 at brightness 6, red 96 (2) stayed dark and red 128 (3) lit,
// so the brightest channel needs at least 3 * 256 / (brightness + 1) of 255.
inline uint16_t dimmestVisible(uint16_t c, uint8_t brightness) {
    const unsigned r = c >> 11, g = (c >> 5) & 0x3F, b = c & 0x1F;
    // The brightest channel on a 0-255 scale.
    const unsigned top = r * 8 > g * 4 ? (r * 8 > b * 8 ? r * 8 : b * 8) : (g * 4 > b * 8 ? g * 4 : b * 8);
    if (top == 0 || brightness == 0) {
        return c;
    }
    const unsigned need = (768 + brightness) / (brightness + 1);
    if (top >= need) {
        return c;
    }
    if (need >= 248) {
        return fullStrength(c);
    }
    // Scale up by need / top, rounding up so the brightest channel reaches it.
    auto up = [&](unsigned v, unsigned max) {
        const unsigned x = (v * need + top - 1) / top;
        return x > max ? max : x;
    };
    return static_cast<uint16_t>((up(r, 31) << 11) | (up(g, 63) << 5) | up(b, 31));
}

// The IOB screen takes the last `showMs` of every `periodMs`.
inline bool iobScreenPhase(unsigned long ms, unsigned long periodMs = 15000, unsigned long showMs = 3000) {
    return ms % periodMs >= periodMs - showMs;
}

#endif  // TREATMENTS_H
