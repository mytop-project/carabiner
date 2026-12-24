#include "window_desktops.h"

static window_desktop_set bit(unsigned position) {
    return position < WINDOW_DESKTOPS_MAX ? (window_desktop_set)1u << position : 0;
}

bool window_desktops_lists(window_desktop_set set, unsigned position) {
    return (set & bit(position)) != 0;
}

bool window_desktops_on_all(window_desktop_set set) {
    return set == WINDOW_DESKTOPS_ALL;
}

bool window_desktops_contains(window_desktop_set set, unsigned position) {
    return window_desktops_on_all(set) || window_desktops_lists(set, position);
}

window_desktop_set window_desktops_only(unsigned position) {
    return bit(position);
}

window_desktop_set window_desktops_add(window_desktop_set set, unsigned position) {
    return bit(position) ? set | bit(position) : set;
}

window_desktop_set window_desktops_remove(window_desktop_set set, unsigned position) {
    return set & ~bit(position);
}

window_desktop_set window_desktops_toggle(window_desktop_set set, unsigned position) {
    return window_desktops_lists(set, position) ? window_desktops_remove(set, position)
                                                : window_desktops_add(set, position);
}

window_desktop_set window_desktops_set_on_all(window_desktop_set set, bool on_all, unsigned current) {
    if (on_all == window_desktops_on_all(set)) return set;
    return on_all ? WINDOW_DESKTOPS_ALL : window_desktops_only(current);
}

unsigned window_desktops_last(window_desktop_set set, unsigned current) {
    if (window_desktops_on_all(set)) return current;
    unsigned last = 0;
    for (unsigned i = 0; i < WINDOW_DESKTOPS_MAX; i++) {
        if (set & bit(i)) last = i;
    }
    return last;
}

window_desktop_set window_desktops_inserted(window_desktop_set set, unsigned position) {
    if (window_desktops_on_all(set) || position >= WINDOW_DESKTOPS_MAX) return set;
    const window_desktop_set below = set & (bit(position) - 1);
    const window_desktop_set above = set & ~(bit(position) - 1);
    return below | (window_desktop_set)(above << 1);
}

window_desktop_set window_desktops_removed(window_desktop_set set, unsigned position, unsigned fallback) {
    if (window_desktops_on_all(set) || position >= WINDOW_DESKTOPS_MAX) return set;
    const bool listed = window_desktops_lists(set, position);
    const window_desktop_set below = set & (bit(position) - 1);
    const window_desktop_set above = (set & ~(bit(position) - 1)) & ~bit(position);
    const window_desktop_set shifted = below | (above >> 1);
    if (listed && shifted == 0) return window_desktops_only(fallback);
    return shifted;
}

window_desktop_set window_desktops_clamp(window_desktop_set set, unsigned count, unsigned fallback) {
    if (window_desktops_on_all(set) || count >= WINDOW_DESKTOPS_MAX) return set;
    const window_desktop_set kept = set & (bit(count) - 1);
    return kept ? kept : window_desktops_only(fallback);
}
