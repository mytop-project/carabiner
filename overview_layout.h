#ifndef CARABINER_OVERVIEW_LAYOUT_H
#define CARABINER_OVERVIEW_LAYOUT_H

#include <stdbool.h>
#include <stddef.h>

// KWin's ExpoLayout (src/plugins/private/expolayout.cpp, KDE 6.8), the window arrangement of Overview and
// Present Windows, ported to C (tracker #1017 piece C). Windows are packed into rows of similar height whose
// width best matches the area's aspect ratio, never scaled above their real size, each fitted into its cell
// keeping its aspect ratio. KDE solves the row breaks with Hirschberg and Larmore's least weight subsequence
// algorithm; with at most OVERVIEW_LAYOUT_MAX windows a plain quadratic search finds the same optimum.

#define OVERVIEW_LAYOUT_MAX 256

struct overview_rect {
    double x, y, width, height;
};

// Arranges `count` windows (their current places, which decide the order inside rows) in `area`. `bottom`
// is the room each cell keeps under its window for the icon and caption, in area pixels (WindowHeapDelegate's
// bottomMargin). Writes one rect per window to `out`. False for no windows, too many, or an empty area.
bool overview_layout(struct overview_rect area, const struct overview_rect *windows, size_t count,
    double bottom, struct overview_rect *out);

#endif
