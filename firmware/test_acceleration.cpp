#include "acceleration.h"
#include "level.h"
#include <cassert>

using playbar::Acceleration;

int sweep(uint32_t interval, int direction, uint32_t start) {
  Acceleration dial;
  int sum = 0;
  for (unsigned i = 0; i < 10; ++i) {
    const int step = dial.step(direction, start + i * interval);
    assert(step * direction >= 1 && step * direction <= 4);
    if (i < 2) assert(step == direction);
    sum += step;
  }
  return sum;
}

int main() {
  for (int dir : {-1, 1}) {
    assert(sweep(200, dir, 1000) == dir * 10);
    assert(sweep(150, dir, 1000) == dir * 10);
    assert(sweep(110, dir, 1000) == dir * 18);
    assert(sweep(70, dir, 1000) == dir * 25);
    assert(sweep(35, dir, UINT32_MAX - 130) == dir * 31);
    assert(sweep(0, dir, 0) == dir * 10);
  }
  Acceleration dial;
  for (unsigned i = 0; i < 5; ++i)
    assert(dial.step(1, i * 30) == std::max(1, int(i)));
  assert(dial.step(1, 120) == 4);
  assert(dial.step(1, 121) == 1);
  assert(dial.step(-1, 122) == -1);
  assert(dial.step(-1, 152) == -1);
  assert(dial.step(-1, 182) == -2);
  assert(dial.step(-1, 332) == -1);
  assert(dial.step(-1, 362) == -1);
  assert(dial.step(-1, 392) == -2);
  dial.reset();
  assert(dial.step(-1, 422) == -1);

  playbar::Level speaker;
  speaker.receive(-1, 94, 500);
  for (unsigned t = 510; t < 690; t += 30)
    speaker.turn(dial.step(1, t), t);
  assert(speaker.shown == 100);
  speaker.turn(dial.step(-1, 700), 700);
  speaker.receive(100, 100, 750);
  assert(speaker.shown == 99 && speaker.target == 99);
  for (unsigned t = 760; t < 2100; t += 30)
    speaker.turn(dial.step(-1, t), t);
  assert(speaker.shown == 0);
  speaker.turn(dial.step(1, 2100), 2100);
  assert(speaker.shown == 1);
}
