#pragma once

#include "stable_value.h"

#include <cstdint>

// The detector writes both humidity digits at nibble addresses 6..9.
// Use the digit patterns checked against this LCD, including its icon bits.
class HumidityDecoder {
public:
    void Observe(uint8_t tens, uint8_t ones, int64_t now_us) {
        // The tens position also drives a status icon on bit 7, which is not
        // part of the digit; every confirmed tens pattern leaves it clear.
        tens &= 0x7F;
        int value = -1;
        if (tens == 0x76 && ones == 0xBF) {
            value = 40;  // Only this complete pair was verified for zero.
        } else {
            int high = tens == 0x5F ? 3 : tens == 0x7D ? 5 : -1;
            int low;
            switch (ones) {
                case 0x76: low = 4; break;
                case 0x17: low = 7; break;
                case 0xFF: low = 8; break;
                // 0xF7 is the same "8" with the icon bit 0x08 cleared, seen
                // while the panel showed 38%.
                case 0xF7: low = 8; break;
                case 0x7F: low = 9; break;
                default: return;
            }
            if (high < 0) return;
            value = high * 10 + low;
        }
        stable_.Observe(value, now_us);
    }

    int Reading(int64_t now_us) const {
        return stable_.Reading();
    }

private:
    StableValue<0, 100, 3> stable_;
};
