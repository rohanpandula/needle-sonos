#pragma once

#include <cstdint>

namespace playbar {

class Press {
 public:
  enum class Event { None, Single, Double };

  // Supply debounced edges as well as idle ticks. The gap ends on the
  // second press, so its release can safely fall outside the first window.
  Event update(bool pressed, uint32_t now) {
    Event event = Event::None;
    if (!down_ && pending_ && now - released_ > max_ms) {
      pending_ = false;
      event = Event::Single;
    }
    if (pressed == down_) return event;
    down_ = pressed;
    if (pressed) {
      if (pending_ && now - released_ < min_ms) {
        // A brief contact opening belongs to the original press.
        pending_ = false;
      } else {
        started_ = now;
      }
      return event;  // A late edge can start a new press and finish a single.
    }

    const uint32_t held = now - started_;
    if (held < min_ms) return Event::None;
    if (held > max_ms) {
      pending_ = false;  // A second hold cancels the entire gesture.
      return Event::None;
    }
    if (pending_) {
      pending_ = false;
      return Event::Double;
    }
    pending_ = true;
    released_ = now;
    return Event::None;
  }

 private:
  static constexpr uint32_t min_ms = 20, max_ms = 450;
  uint32_t started_{}, released_{};
  bool down_{}, pending_{};
};

}  // namespace playbar
