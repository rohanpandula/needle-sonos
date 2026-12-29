#pragma once

#include <algorithm>
#include <cstdint>

namespace playbar {
class Acceleration {
 public:
  void reset() { direction_ = 0; }

  // One encoder event in, one signed volume change out. Never add motion
  // after the hand stops, or transfer speed across a direction change.
  int step(int direction, uint32_t now) {
    const uint32_t gap = now - last_;
    if (direction != direction_ || gap >= 150) {
      direction_ = direction;
      last_ = now;
      previous_gap_ = 0;
      multiplier_ = 1;
      repeated_ = false;
      return direction;
    }

    // ESPHome can replay several edges together after drawing the screen.
    // The first duplicate can keep an established speed. Additional edges
    // count once each and the whole batch provides just one timing sample.
    if (gap < 8) {
      const int gain = repeated_ ? 1 : multiplier_;
      repeated_ = true;
      return direction * gain;
    }
    repeated_ = false;
    last_ = now;

    // Wait for two real intervals, then climb at most one tier per step.
    // The last two intervals smooth out small timing variations in the loop.
    if (previous_gap_) {
      const uint32_t span = previous_gap_ + gap;
      const int requested = span <= 90 ? 4 : span <= 170 ? 3 : 2;
      multiplier_ = std::min(multiplier_ + 1, requested);
    }
    previous_gap_ = gap;
    return direction * multiplier_;
  }

 private:
  uint32_t last_{}, previous_gap_{};
  int direction_{}, multiplier_{1};
  bool repeated_{};
};
}  // namespace playbar
