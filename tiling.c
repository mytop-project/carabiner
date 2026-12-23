#include "tiling.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kconfig_file.h"

void tiling_config_defaults(struct tiling_config *config) {
    config->electric_border_tiling = true;
    config->electric_border_maximize = true;
    config->electric_border_corner_ratio = 0.25;
}

// KConfig's bool words (KConfigGroup::readEntry for bool): true, on, yes and 1 are true; false, off, no, 0 false.
static bool read_bool(const char *text, const char *key, bool *out) {
    char value[32];
    if (!kconfig_text_value(text, "Windows", key, value, sizeof(value))) return false;
    if (!strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes") || !strcmp(value, "1")) {
        *out = true;
        return true;
    }
    if (!strcasecmp(value, "false") || !strcasecmp(value, "off") || !strcasecmp(value, "no") || !strcmp(value, "0")) {
        *out = false;
        return true;
    }
    return false;
}

// A plain decimal number with an optional fraction, read without the locale (KConfig writes "0.25" everywhere).
static bool parse_ratio(const char *value, double *out) {
    const char *p = value;
    double whole = 0, scale = 1, fraction = 0;
    bool digits = false;
    while (isdigit((unsigned char)*p)) {
        whole = whole * 10 + (*p++ - '0');
        digits = true;
    }
    if (*p == '.') {
        p++;
        while (isdigit((unsigned char)*p)) {
            scale /= 10;
            fraction += (*p++ - '0') * scale;
            digits = true;
        }
    }
    if (!digits || *p) return false;
    *out = whole + fraction;
    return true;
}

void tiling_config_from_kwinrc(const char *text, struct tiling_config *config) {
    tiling_config_defaults(config);
    if (!text) return;
    read_bool(text, "ElectricBorderTiling", &config->electric_border_tiling);
    read_bool(text, "ElectricBorderMaximize", &config->electric_border_maximize);
    char value[32];
    double ratio;
    // KWin clamps nothing here; a ratio past one half would make every side position a quarter, so keep 0..0.5.
    if (kconfig_text_value(text, "Windows", "ElectricBorderCornerRatio", value, sizeof(value))
            && parse_ratio(value, &ratio) && ratio <= 0.5) {
        config->electric_border_corner_ratio = ratio;
    }
}

uint32_t tiling_sanitize(uint32_t mode) {
    mode &= TILE_HORIZONTAL | TILE_VERTICAL;
    if ((mode & TILE_HORIZONTAL) == TILE_HORIZONTAL) mode &= ~(uint32_t)TILE_HORIZONTAL;
    if ((mode & TILE_VERTICAL) == TILE_VERTICAL) mode &= ~(uint32_t)TILE_VERTICAL;
    return mode;
}

uint32_t tiling_combine(uint32_t mode, uint32_t other) {
    // A window in a half that is asked for one of the two crossing sides goes to the quarter; asked for the
    // opposite side, it goes straight to that half.
    const bool no_horizontal = (other & TILE_HORIZONTAL) == TILE_NONE;
    const bool no_vertical = (other & TILE_VERTICAL) == TILE_NONE;
    if (no_horizontal != no_vertical) {
        if (mode == TILE_LEFT) return (other & ~(uint32_t)TILE_RIGHT) | TILE_LEFT;
        if (mode == TILE_RIGHT) return (other & ~(uint32_t)TILE_LEFT) | TILE_RIGHT;
        if (mode == TILE_TOP) return (other & ~(uint32_t)TILE_BOTTOM) | TILE_TOP;
        if (mode == TILE_BOTTOM) return (other & ~(uint32_t)TILE_TOP) | TILE_BOTTOM;
    }
    // From a quarter (or from nothing), the opposite side drops a side, the same side adds it.
    uint32_t combined = other;
    if (mode & TILE_LEFT) combined = (other & TILE_RIGHT) ? combined & ~(uint32_t)TILE_RIGHT : combined | TILE_LEFT;
    if (mode & TILE_RIGHT) combined = (other & TILE_LEFT) ? combined & ~(uint32_t)TILE_LEFT : combined | TILE_RIGHT;
    if (mode & TILE_TOP) combined = (other & TILE_BOTTOM) ? combined & ~(uint32_t)TILE_BOTTOM : combined | TILE_TOP;
    if (mode & TILE_BOTTOM) combined = (other & TILE_TOP) ? combined & ~(uint32_t)TILE_TOP : combined | TILE_BOTTOM;
    return combined;
}

bool tiling_geometry(uint32_t mode, struct tile_box area, struct tile_box *out) {
    mode = tiling_sanitize(mode);
    if (mode == TILE_NONE || area.width <= 0 || area.height <= 0) return false;
    const int half_width = area.width / 2, half_height = area.height / 2;
    struct tile_box box = area;
    if (mode & TILE_LEFT) {
        box.width = half_width;
    } else if (mode & TILE_RIGHT) {
        box.x = area.x + half_width;
        box.width = area.width - half_width;
    }
    if (mode & TILE_TOP) {
        box.height = half_height;
    } else if (mode & TILE_BOTTOM) {
        box.y = area.y + half_height;
        box.height = area.height - half_height;
    }
    if (box.width <= 0 || box.height <= 0) return false;
    *out = box;
    return true;
}

static bool same_row(struct tile_box a, struct tile_box reference) {
    return a.y < reference.y + reference.height && a.y + a.height > reference.y;
}

static bool same_column(struct tile_box a, struct tile_box reference) {
    return a.x < reference.x + reference.width && a.x + a.width > reference.x;
}

size_t tiling_next_display(const struct tile_box *boxes, size_t count, size_t reference,
        enum tiling_direction direction) {
    if (reference >= count) return reference;
    const struct tile_box ref = boxes[reference];
    const bool horizontal = direction == TILING_WEST || direction == TILING_EAST;
    // Centres doubled, so odd sizes compare exactly.
    const long ref_centre = horizontal ? 2L * ref.x + ref.width : 2L * ref.y + ref.height;
    size_t best = reference;
    long best_centre = 0;
    for (size_t i = 0; i < count; i++) {
        if (i == reference) continue;
        const struct tile_box box = boxes[i];
        if (box.width <= 0 || box.height <= 0) continue;
        if (horizontal ? !same_row(box, ref) : !same_column(box, ref)) continue;
        const long centre = horizontal ? 2L * box.x + box.width : 2L * box.y + box.height;
        // KWin sorts by centre and takes the neighbour in the list: the nearest centre on that side.
        const bool forward = direction == TILING_EAST || direction == TILING_SOUTH;
        if (forward ? centre <= ref_centre : centre >= ref_centre) continue;
        if (best == reference || (forward ? centre < best_centre : centre > best_centre)) {
            best = i;
            best_centre = centre;
        }
    }
    return best;
}

struct tiling_shortcut_result tiling_shortcut(const struct tiling_shortcut_input *input) {
    struct tiling_shortcut_result result = {0};
    uint32_t mode = input->requested & (TILE_HORIZONTAL | TILE_VERTICAL);
    if (mode == TILE_NONE) return result;
    const uint32_t old = input->current;
    if (old == TILE_NONE && !input->maximized) {
        // A brand new tile: keep the floating box so the window can go back to it.
        result.remember_restore = true;
        result.mode = tiling_sanitize(mode);
        return result;
    }
    // Quarter shortcuts set their corner as asked; a single side is combined with the tile the window is in.
    uint32_t combined = (mode == TILE_LEFT || mode == TILE_RIGHT || mode == TILE_TOP || mode == TILE_BOTTOM)
        ? tiling_combine(mode, old) : mode;
    if (combined == old) {
        // Asked for the side it is already on: move to the next display that way, with the side swapped.
        const uint32_t horizontal = mode & TILE_HORIZONTAL, vertical = mode & TILE_VERTICAL;
        if (horizontal == TILE_LEFT && input->has_display[TILING_WEST]) result.move_horizontal = -1;
        if (horizontal == TILE_RIGHT && input->has_display[TILING_EAST]) result.move_horizontal = 1;
        if (vertical == TILE_TOP && input->has_display[TILING_NORTH]) result.move_vertical = -1;
        if (vertical == TILE_BOTTOM && input->has_display[TILING_SOUTH]) result.move_vertical = 1;
        if (result.move_horizontal) {
            combined = (~combined & TILE_HORIZONTAL) | (combined & TILE_VERTICAL);
        }
        if (result.move_vertical) {
            combined = (~combined & TILE_VERTICAL) | (combined & TILE_HORIZONTAL);
        }
    }
    result.mode = tiling_sanitize(combined);
    return result;
}

static bool box_contains(struct tile_box box, double x, double y) {
    return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

struct tiling_drag_zone tiling_drag_zone(const struct tiling_config *config, const struct tiling_drag_input *input) {
    struct tiling_drag_zone zone = {0};
    const struct tile_box area = input->area;
    if (!box_contains(input->display, input->x, input->y) || area.width <= 0 || area.height <= 0) return zone;
    const double x = input->x, y = input->y;
    uint32_t tile = TILE_NONE;
    if (config->electric_border_tiling) {
        if (x <= area.x + TILING_SIDE_ZONE_PX) {
            tile = TILE_LEFT;
            zone.inner_border = input->display_left;
        } else if (x >= area.x + area.width - TILING_SIDE_ZONE_PX) {
            tile = TILE_RIGHT;
            zone.inner_border = input->display_right;
        }
    }
    if (tile != TILE_NONE) {
        const double corner = area.height * config->electric_border_corner_ratio;
        if (y <= area.y + corner) {
            tile |= TILE_TOP;
        } else if (y >= area.y + area.height - corner) {
            tile |= TILE_BOTTOM;
        }
        zone.mode = tile;
    } else if (config->electric_border_maximize && y <= area.y + TILING_TOP_ZONE_PX && input->maximizable) {
        zone.maximize = true;
        zone.inner_border = input->display_above;
    }
    return zone;
}

const char *tiling_mode_name(uint32_t mode) {
    switch (tiling_sanitize(mode)) {
    case TILE_LEFT: return "left";
    case TILE_RIGHT: return "right";
    case TILE_TOP: return "top";
    case TILE_BOTTOM: return "bottom";
    case TILE_TOP | TILE_LEFT: return "top-left";
    case TILE_TOP | TILE_RIGHT: return "top-right";
    case TILE_BOTTOM | TILE_LEFT: return "bottom-left";
    case TILE_BOTTOM | TILE_RIGHT: return "bottom-right";
    default: return "none";
    }
}
