#include "src/tiles/config/grid_layout.h"
#include <stdio.h>
using namespace grid_layout;
int main() { printf("%dx%d", HOMETILES_LINUX_WIDTH, HOMETILES_LINUX_HEIGHT);
  for (Layout l : {Layout::kClassic, Layout::kBar, Layout::kPortrait}) { if (!available(l)) { printf(" | %s -", key(l)); continue; }
    const Shown g = layout_grid(l); printf(" | %s %dx%g", key(l), g.cols, g.rows + (g.half_row ? 0.5 : 0)); } puts(""); }
