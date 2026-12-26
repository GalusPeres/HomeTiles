#include "ht_output.h"
#include <stdio.h>
int main() {
  HtPointer p; int x, y; int bad = 0;
  auto want = [&](bool d, int wx, const char* what) { const bool g = p.read(x, y); if (g != d || x != wx) { printf("FAIL %s: down=%d x=%d\n", what, g, x); bad++; } };
  p.set(10, 5, true); p.set(10, 5, false);                       // tap within one poll
  want(true, 10, "tap press"); want(false, 10, "tap release"); want(false, 10, "idle");
  p.set(600, 5, false); p.set(600, 5, true); for (int i = 590; i >= 100; i -= 10) p.set(i, 5, true); p.set(100, 5, false);  // swipe within one poll
  want(false, 600, "hover"); want(true, 600, "swipe start"); want(true, 100, "swipe end"); want(false, 100, "swipe release");
  p.set(1, 1, true); want(true, 1, "hold"); want(true, 1, "still held"); p.set(2, 1, true); p.set(3, 1, true); want(true, 3, "moves merged");
  puts(bad ? "failed" : "pointer ok"); return bad;
}
