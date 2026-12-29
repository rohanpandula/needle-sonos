#include "press.h"
#include <cassert>

using playbar::Press;
using Event = Press::Event;

static void double_press(uint32_t t, uint32_t first, uint32_t gap, uint32_t second) {
  Press p;
  assert(p.update(true, t) == Event::None);
  assert(p.update(false, t += first) == Event::None);
  for (uint32_t ms = 25; ms < gap; ms += 25)
    assert(p.update(false, t + ms) == Event::None);
  assert(p.update(true, t += gap) == Event::None);
  for (uint32_t ms = 25; ms < second; ms += 25)
    assert(p.update(true, t + ms) == Event::None);
  assert(p.update(false, t += second) == Event::Double);
  assert(p.update(false, t) == Event::None);
  assert(p.update(false, t + 500) == Event::None);
}

int main() {
  double_press(0, 20, 20, 20);
  double_press(25, 450, 450, 450);
  double_press(UINT32_MAX - 40, 100, 125, 100);
  double_press(UINT32_MAX - 140, 100, 125, 100);
  double_press(UINT32_MAX - 280, 100, 125, 100);

  Press p;
  assert(p.update(false, 0) == Event::None);
  assert(p.update(true, 0) == Event::None);
  assert(p.update(false, 80) == Event::None);
  assert(p.update(false, 530) == Event::None);
  assert(p.update(false, 531) == Event::Single);
  assert(p.update(false, 600) == Event::None);

  // A delayed tick cannot swallow a new press outside the double window.
  assert(p.update(true, 700) == Event::None);
  assert(p.update(false, 755) == Event::None);
  assert(p.update(true, 1206) == Event::Single);
  assert(p.update(false, 1300) == Event::None);
  assert(p.update(false, 1775) == Event::Single);

  // Long presses, including one after a short press, do nothing.
  assert(p.update(true, 2000) == Event::None);
  assert(p.update(false, 2451) == Event::None);
  assert(p.update(false, 3000) == Event::None);
  assert(p.update(true, 3100) == Event::None);
  assert(p.update(false, 3200) == Event::None);
  assert(p.update(true, 3350) == Event::None);
  assert(p.update(true, 3900) == Event::None);
  assert(p.update(false, 4000) == Event::None);
  assert(p.update(false, 4500) == Event::None);

  // A brief pulse or contact opening cannot create a double.
  assert(p.update(true, 4600) == Event::None);
  assert(p.update(false, 4619) == Event::None);
  assert(p.update(false, 5100) == Event::None);
  assert(p.update(true, 5200) == Event::None);
  assert(p.update(false, 5250) == Event::None);
  assert(p.update(true, 5269) == Event::None);
  assert(p.update(false, 5320) == Event::None);
  assert(p.update(true, 5400) == Event::None);
  assert(p.update(false, 5419) == Event::None);
  assert(p.update(false, 5771) == Event::Single);

  assert(p.update(true, UINT32_MAX - 99) == Event::None);
  assert(p.update(false, UINT32_MAX - 49) == Event::None);
  assert(p.update(false, 400) == Event::None);
  assert(p.update(false, 401) == Event::Single);
}
