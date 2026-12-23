#include "overview_layout.h"

#include <math.h>
#include <stdlib.h>

// ExpoLayout's defaults (expolayout.h).
static const double SEARCH_TOLERANCE = 0.2;
static const double IDEAL_WIDTH_RATIO = 0.8;
static const double RELATIVE_MARGIN = 0.07;
static const double RELATIVE_MIN_LENGTH = 0.15;
static const double MAX_GAP_RATIO = 1.5;
static const double MAX_SCALE = 1.0;

struct packing {
    double width, height;
    size_t layer_count;
    size_t starts[OVERVIEW_LAYOUT_MAX + 1]; // layer i holds sorted windows [starts[i], starts[i + 1])
};

struct workspace {
    const struct overview_rect *sizes; // adjusted sizes, margins included
    const size_t *ids;                 // window ids sorted by height, then centre y
    double cum[OVERVIEW_LAYOUT_MAX + 1];
    size_t count;
};

static double clampd(double value, double low, double high) {
    return value < low ? low : value > high ? high : value;
}

// getLayerStartPos's weight: the penalty of putting sorted windows [start, end) in one layer.
static double weight(const struct workspace *w, double max_width, double ideal, size_t start, size_t end) {
    const double width = w->cum[end] - w->cum[start];
    if (width < ideal) return (width - ideal) * (width - ideal) / ideal / ideal;
    const double penalty = (double)(w->count + 1);
    return penalty * (width - ideal) * (width - ideal) / (max_width - ideal) / (max_width - ideal);
}

static void find_packing(const struct workspace *w, double strip, struct packing *out) {
    const double ideal = strip * IDEAL_WIDTH_RATIO;
    double least[OVERVIEW_LAYOUT_MAX + 1];
    size_t from[OVERVIEW_LAYOUT_MAX + 1];
    least[0] = 0;
    from[0] = 0;
    for (size_t end = 1; end <= w->count; end++) {
        least[end] = INFINITY;
        from[end] = 0;
        for (size_t start = 0; start < end; start++) {
            const double value = least[start] + weight(w, strip, ideal, start, end);
            if (value < least[end]) {
                least[end] = value;
                from[end] = start;
            }
        }
    }
    size_t reversed[OVERVIEW_LAYOUT_MAX + 1], n = 0;
    for (size_t at = w->count;; at = from[at]) {
        reversed[n++] = at;
        if (!at) break;
    }
    out->layer_count = n - 1;
    out->width = out->height = 0;
    for (size_t i = 0; i < n; i++) out->starts[i] = reversed[n - 1 - i];
    for (size_t layer = 0; layer < out->layer_count; layer++) {
        const size_t start = out->starts[layer], end = out->starts[layer + 1];
        const double width = w->cum[end] - w->cum[start];
        if (width > out->width) out->width = width;
        out->height += w->sizes[w->ids[end - 1]].height; // the tallest, as sorted
    }
}

struct sort_key {
    size_t id;
    double height, center_y;
};

static int by_height(const void *a, const void *b) {
    const struct sort_key *x = a, *y = b;
    if (x->height != y->height) return x->height < y->height ? -1 : 1;
    if (x->center_y != y->center_y) return x->center_y < y->center_y ? -1 : 1;
    return x->id < y->id ? -1 : x->id > y->id ? 1 : 0; // keeps qsort stable
}

bool overview_layout(struct overview_rect area, const struct overview_rect *windows, size_t count,
        double bottom, struct overview_rect *out) {
    if (!count || count > OVERVIEW_LAYOUT_MAX || !(area.width >= 1) || !(area.height >= 1)) return false;
    // updatePolish: a first guess of the scale turns the caption room into window-sized margins.
    double total = 0;
    for (size_t i = 0; i < count; i++) {
        total += fmax(windows[i].width, 1) * fmax(windows[i].height, 1);
    }
    const double guess = clampd(sqrt(area.width * area.height / total) * 0.7, 0.1, 10.0);
    const double extra_bottom = bottom > 0 ? bottom / guess : 0;

    // layout() and adjustSizes()
    const double short_side = fmin(area.width, area.height);
    const double margin = short_side * RELATIVE_MARGIN;
    const double min_w = RELATIVE_MIN_LENGTH * area.width, min_h = RELATIVE_MIN_LENGTH * area.height;
    const double max_w = 4 * area.width, max_h = 4 * area.height;
    static struct overview_rect sizes[OVERVIEW_LAYOUT_MAX];
    double centers_x[OVERVIEW_LAYOUT_MAX];
    struct sort_key keys[OVERVIEW_LAYOUT_MAX];
    for (size_t i = 0; i < count; i++) {
        const struct overview_rect r = {windows[i].x, windows[i].y, fmax(windows[i].width, 1),
            fmax(windows[i].height, 1) + extra_bottom};
        centers_x[i] = r.x + r.width / 2;
        keys[i] = (struct sort_key){i, 0, r.y + r.height / 2};
        sizes[i].width = clampd(r.width, min_w, max_w) + 2 * margin;
        sizes[i].height = clampd(r.height, min_h, max_h) + 2 * margin;
        keys[i].height = sizes[i].height;
    }

    // findGoodPacking: rows of similar height, strip width found by bisection on the aspect ratio.
    qsort(keys, count, sizeof(keys[0]), by_height);
    static struct workspace w;
    static size_t ids[OVERVIEW_LAYOUT_MAX];
    w.sizes = sizes;
    w.ids = ids;
    w.count = count;
    w.cum[0] = 0;
    double strip_min = 0, strip_max = 0;
    for (size_t i = 0; i < count; i++) {
        ids[i] = keys[i].id;
        const double width = sizes[ids[i]].width;
        w.cum[i + 1] = w.cum[i] + width;
        if (width > strip_min) strip_min = width;
        strip_max += width;
    }
    strip_min /= IDEAL_WIDTH_RATIO;
    strip_max /= IDEAL_WIDTH_RATIO;
    const double target = area.height / area.width;
    static struct packing narrow, wide, middle;
    const struct packing *best;
    find_packing(&w, strip_min, &narrow);
    if (narrow.height / narrow.width <= target) {
        best = &narrow;
    } else {
        find_packing(&w, strip_max, &wide);
        if (wide.height / wide.width >= target) {
            best = &wide;
        } else {
            while (strip_max / strip_min > 1 + SEARCH_TOLERANCE) {
                const double mid = sqrt(strip_min * strip_max);
                find_packing(&w, mid, &middle);
                if (middle.height / middle.width > target) {
                    strip_min = mid;
                    narrow = middle;
                } else {
                    strip_max = middle.width;
                    wide = middle;
                }
            }
            const double scale_narrow = fmin(area.width / narrow.width, area.height / narrow.height);
            const double scale_wide = fmin(area.width / wide.width, area.height / wide.height);
            best = scale_narrow > scale_wide ? &narrow : &wide;
        }
    }

    // refineAndApplyPacking
    double scale = fmin(area.width / best->width, area.height / best->height);
    scale = fmin(scale, MAX_SCALE);
    const double scaled_margin = margin * scale;
    const double max_gap = MAX_GAP_RATIO * 2 * scaled_margin;
    const double extra_y = area.height - best->height * scale;
    const double gap_y = fmin(max_gap, extra_y / (best->layer_count + 1));
    double y = area.y + (extra_y - gap_y * (best->layer_count - 1)) / 2;
    struct overview_rect cells[OVERVIEW_LAYOUT_MAX];
    for (size_t layer = 0; layer < best->layer_count; layer++) {
        const size_t start = best->starts[layer], end = best->starts[layer + 1];
        const double layer_height = sizes[ids[end - 1]].height;
        const double layer_width = w.cum[end] - w.cum[start];
        const size_t n = end - start;
        const double extra_x = area.width - layer_width * scale;
        const double gap_x = fmin(max_gap, extra_x / (n + 1));
        double x = area.x + (extra_x - gap_x * (n - 1)) / 2;
        // Left to right by the windows' current centres, to keep movement small.
        size_t order[OVERVIEW_LAYOUT_MAX];
        for (size_t i = 0; i < n; i++) {
            size_t id = ids[start + i], j = i;
            while (j && centers_x[order[j - 1]] > centers_x[id]) {
                order[j] = order[j - 1];
                j--;
            }
            order[j] = id;
        }
        for (size_t i = 0; i < n; i++) {
            const size_t id = order[i];
            const double width = sizes[id].width * scale, height = sizes[id].height * scale;
            const double top = y + (layer_height - sizes[id].height) * scale / 2;
            cells[id] = (struct overview_rect){x + scaled_margin, top + scaled_margin,
                width - 2 * scaled_margin, height - 2 * scaled_margin};
            x += width + gap_x;
        }
        y += layer_height * scale + gap_y;
    }

    // Back in updatePolish: take the caption room off each cell and fit the window in what is left.
    for (size_t i = 0; i < count; i++) {
        struct overview_rect target = cells[i];
        if (bottom > 0 && target.height - bottom > 0) target.height -= bottom;
        const double width = fmax(windows[i].width, 1), height = fmax(windows[i].height, 1);
        const double fit = fmin(target.width / width, target.height / height);
        out[i].width = width * fit;
        out[i].height = height * fit;
        out[i].x = target.x + (target.width - out[i].width) / 2;
        out[i].y = target.y + (target.height - out[i].height) / 2;
    }
    return true;
}
