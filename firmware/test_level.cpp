#include "level.h"
#include <cassert>

int main() {
  playbar::Level v;
  v.turn(1, 0);
  assert(v.shown == -1 && v.target == -1);
  v.turn(-1, 10);
  v.receive(-1, 21, 100);
  v.turn(1, 110);
  v.turn(1, 150);
  v.receive(22, 22, 1050);
  assert(v.shown == 23 && v.target == 23);
  v.turn(1, 1110);
  v.turn(1, 1210);
  v.receive(23, 23, 2040);
  v.receive(25, -1, 3240);
  v.expire(3250);
  assert(v.shown == 25 && v.target == 25);
  v.receive(25, 25, 4100);
  assert(v.shown == 25 && v.target == -1);

  // An external change is valid once the dial has settled. A poll started
  // before the next turn must not replace the new target.
  v.receive(-1, 20, 4600);
  v.turn(1, 4700);
  v.receive(-1, 20, 4710);
  assert(v.shown == 21 && v.target == 21);
  v.turn(-1, 4800);
  v.receive(21, 21, 4900);
  assert(v.target == 20 && v.shown == 20);
  v.expire(9100, true);
  assert(v.target == 20);
  v.receive(20, 20, 9210);
  assert(v.shown == 20 && v.target == -1);

  // A prolonged outage or output change must discard unconfirmed settings.
  v.turn(1, 9300);
  v.expire(13600);
  assert(v.target == -1 && v.shown == -1);
  v.receive(-1, 18, 14000);
  v.turn(1, 14010);
  v.leave();
  v.receive(19, 19, 14100);
  assert(v.target == -1 && v.shown == -1);
  v.receive(-1, 0, 15000);
  v.turn(-1, 15100);
  assert(v.target == -1 && v.shown == 0);
  v.receive(-1, 100, 15200);
  v.turn(1, 15300);
  assert(v.target == -1 && v.shown == 100);
  v.expire(30300);
  assert(v.shown == -1);

  // A short reconnect must preserve net movement, even if some turns
  // arrived while the display was loading. Old gestures must not replay.
  v.turn(-1, 30400);
  v.turn(-1, 30500);
  v.turn(1, 30600);
  v.receive(-1, 17, 30800);
  assert(v.target == 16 && v.shown == 16);
  v.receive(16, 16, 30950);
  v.turn(1, 39000);
  assert(v.target == -1 && v.shown == -1);
  v.receive(-1, 24, 39700);
  assert(v.target == 25 && v.shown == 25);
  v.leave();
  v.turn(1, 40000);
  v.receive(-1, 20, 43000);
  assert(v.target == -1 && v.shown == 20);
  v.expire(59000);
  v.turn(1, 59000);
  v.leave();
  v.receive(-1, 10, 59100);
  assert(v.shown == 10 && v.target == -1);

  v.receive(-1, 42, UINT32_MAX - 200);
  v.turn(1, UINT32_MAX - 10);
  v.expire(300);
  assert(v.target == 43 && v.shown == 43);
  v.expire(4300);
  assert(v.target == -1 && v.shown == -1);
}
