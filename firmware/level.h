#pragma once

#include <algorithm>
#include <cstdint>

namespace playbar {
// Keep user intent separate from the speaker's last reply. No intermediate
// acknowledgement, overdue poll, or timeout can replace a newer turn.
struct Level {
  int shown{-1};
  int target{-1};
  int buffered{};
  uint32_t turned{}, confirmed{};
  bool fresh(uint32_t now) const { return shown >= 0 && now - confirmed < 15000; }
  bool recent(uint32_t now) const { return shown >= 0 && now - confirmed < 7000; }

  // Never bring back an unsent or uncertain setting after switching outputs.
  void leave() {
    buffered = 0;
    if (target >= 0) shown = -1;
    target = -1;
  }

  void turn(int step, uint32_t now) {
    if (target < 0 && !recent(now)) {
      // When the network is coming back, apply recent movement relative to
      // the next real reading. Never guess a level or replay old movements.
      if (now - turned > 2500) buffered = 0;
      buffered = std::clamp(buffered + step, -100, 100);
      turned = now;
      shown = -1;
      return;
    }
    const int next = std::clamp(shown + step, 0, 100);
    if (next == shown) return;
    target = shown = next;
    turned = now;
  }

  void receive(int sent, int result, uint32_t now) {
    if (result < 0 || result > 100 || (sent >= 0 && target < 0)) return;
    confirmed = now;
    if (target < 0) {
      shown = result;
      const int delta = buffered;
      buffered = 0;
      if (delta && now - turned <= 2500) turn(delta, now);
    } else if (sent == target && result == target) {
      target = -1;
    }
  }

  void expire(uint32_t now, bool setting = false) {
    if (now - turned > 2500) buffered = 0;
    if ((target >= 0 && now - turned > 4200 && !setting) || (target < 0 && !fresh(now))) {
      target = shown = -1;
    }
  }
};
}  // namespace playbar
