#pragma once
#include <cstdint>

class Co2Decoder {
public:
    // One complete LCD write, ordered from units to thousands.
    void Observe(const uint8_t* nibbles, int64_t now) {
        constexpr uint8_t segments[] = {0xFA, 0x60, 0xD6, 0xF4, 0x6C,
                                        0xBC, 0xBE, 0xE0, 0xFE, 0xFC};
        int ppm = 0;
        for (int pos = 3; pos >= 0; --pos) {
            const int byte = (nibbles[2 * pos] << 4) | nibbles[2 * pos + 1];
            // Bit zero is separate from the seven numeral segments.
            int digit = 0;
            while (digit < 10 && segments[digit] != (byte & 0xFE)) ++digit;
            if (digit == 10) return;
            ppm = 10 * ppm + digit;
        }
        // Allow normal movement between independent writes. An isolated
        // corrupted thousands digit must not immediately reach the speaker.
        if (previous_ >= 0 && now - previous_at_ <= 10000000 &&
            ppm >= previous_ - 10 && ppm <= previous_ + 10) {
            confirmed_ = ppm;
            confirmed_at_ = now;
        }
        previous_ = ppm;
        previous_at_ = now;
    }
    int Reading(int64_t now) const {
        return now - confirmed_at_ <= 20000000 ? confirmed_ : -1;
    }
private:
    int previous_ = -1, confirmed_ = -1;
    int64_t previous_at_ = 0, confirmed_at_ = 0;
};
