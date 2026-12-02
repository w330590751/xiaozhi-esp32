#pragma once

#include <cstdint>

// The detector refreshes a few digits at a time, so a settled snapshot can
// still contain a half-updated value. Publish a field only after two settled
// snapshots agree, and keep the last agreed value while the digits stay put.
// kStep is the largest change that may be confirmed by two nearby samples.
// A bigger jump (a dropped segment turning 0 into 8) must persist for
// kResyncUs before it is believed. kStep = 0 disables the check.
template <int kMin, int kMax, int kStep = 0>
class StableValue {
public:
    void Observe(int value, int64_t now_us) {
        if (value < kMin || value > kMax) {
            return;
        }
        if (value != candidate_) {
            candidate_ = value;
            candidate_us_ = now_us;
            return;
        }
        if (kStep > 0 && confirmed_ >= 0) {
            const int delta = value > confirmed_ ? value - confirmed_ : confirmed_ - value;
            if (delta > kStep && now_us - candidate_us_ < kResyncUs) {
                return;
            }
        }
        if (now_us - candidate_us_ <= kCandidateWindowUs) {
            confirmed_ = value;
            confirmed_us_ = now_us;
        }
    }

    int Reading() const {
        // Digits that did not change are not rewritten, so never age out.
        return confirmed_; 
    }

private:
    static constexpr int64_t kCandidateWindowUs = 15000000;
    static constexpr int64_t kResyncUs = 45000000;
    int candidate_ = -1;
    int confirmed_ = -1;
    int64_t candidate_us_ = 0;
    int64_t confirmed_us_ = 0;
};
