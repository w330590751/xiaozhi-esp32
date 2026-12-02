#pragma once

#include "stable_value.h"

#include <cstdint>

// Temperature digits are inferred from confirmed segment anchors, so a single
// torn frame can look plausible. Require two settled frames to agree before
// publishing, and reject values outside the detector's indoor range.
class TemperatureDecoder {
public:
    void Observe(int tens, int ones, int64_t now_us) {
        if (tens < 0 || tens > 9 || ones < 0 || ones > 9) {
            return;
        }
        const int value = tens * 10 + ones;
        if (value < kMinCelsius || value > kMaxCelsius) {
            return;
        }
        stable_.Observe(value, now_us);
    }

    int Reading(int64_t now_us) const {
        return stable_.Reading();
    }

private:
    static constexpr int kMinCelsius = 0;
    static constexpr int kMaxCelsius = 60;
    StableValue<kMinCelsius, kMaxCelsius> stable_;
};
