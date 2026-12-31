#include "output_setups.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct saved_output {
    char id[SETUPS_ID_LEN];
    struct setup_state state;
};

struct saved_setup {
    bool lid_closed;
    size_t count;
    struct saved_output outputs[SETUPS_MAX_OUTPUTS];
};

struct setup_store {
    size_t count;
    struct saved_setup *setups;   // SETUPS_MAX_SETUPS slots, most recent first
};

struct setup_store *setup_store_create(void) {
    struct setup_store *store = calloc(1, sizeof(*store));
    if (!store) return NULL;
    store->setups = calloc(SETUPS_MAX_SETUPS, sizeof(*store->setups));
    if (!store->setups) {
        free(store);
        return NULL;
    }
    return store;
}

void setup_store_destroy(struct setup_store *store) {
    if (!store) return;
    free(store->setups);
    free(store);
}

// ------------------------------------------------------------------ rules

size_t setup_choose_mode(const struct setup_output *output) {
    // Preferred (native) mode at the best refresh of the same size, when that is at least 50 Hz.
    // Otherwise the biggest usable (at least 50 Hz) mode. After KWin's chooseMode.
    if (output->mode_count == 0) return 0;
    long best_pixels = -1;
    for (size_t i = 0; i < output->mode_count; i++) {
        if (output->modes[i].preferred) {
            const long pixels = (long)output->modes[i].width * output->modes[i].height;
            if (pixels > best_pixels) best_pixels = pixels;
        }
    }
    const bool vga = strstr(output->id, "VGA") != NULL;
    if (best_pixels >= 0 && !vga) {
        size_t native = output->mode_count;
        for (size_t i = 0; i < output->mode_count; i++) {
            if (output->modes[i].preferred && (long)output->modes[i].width * output->modes[i].height == best_pixels) {
                native = i;
                break;
            }
        }
        size_t pick = native;
        for (size_t i = 0; i < output->mode_count; i++) {
            if (output->modes[i].width == output->modes[native].width
                    && output->modes[i].height == output->modes[native].height
                    && output->modes[i].refresh > output->modes[pick].refresh) {
                pick = i;
            }
        }
        if (output->modes[pick].refresh >= 50000) return pick;
    }
    size_t pick = 0;
    bool usable = false;
    for (size_t i = 0; i < output->mode_count; i++) {
        const struct setup_mode *mode = &output->modes[i];
        const bool fast = mode->refresh >= 50000;
        const long pixels = (long)mode->width * mode->height;
        const long pick_pixels = (long)output->modes[pick].width * output->modes[pick].height;
        if (fast && !usable) {
            pick = i;
            usable = true;
        } else if (fast == usable && (pixels > pick_pixels
                || (pixels == pick_pixels && mode->refresh > output->modes[pick].refresh))) {
            pick = i;
        }
    }
    return pick;
}

static double clampd(double v, double lo, double hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

double setup_choose_scale(const struct setup_output *output, int mode_width, int mode_height) {
    if (output->height_mm < 3 || output->width_mm < 3) return 1.0;
    double target_dpi, min_size;
    if (output->internal) {
        const int smaller = output->width_mm < output->height_mm ? output->width_mm : output->height_mm;
        if (output->laptop_lid) {
            target_dpi = 125;
            min_size = 800;
        } else if (smaller > 90) {
            target_dpi = 130;
            min_size = 720;
        } else {
            target_dpi = 150;
            min_size = 360;
        }
    } else {
        target_dpi = output->height_mm > 500 ? 30.5 : 96;
        min_size = 800;
    }
    const double dpi_x = mode_width / (output->width_mm / 25.4);
    const double max_x = clampd(mode_width / min_size, 1.0, 3.0);
    const double scale_x = clampd(dpi_x / target_dpi, 1.0, max_x);
    const double dpi_y = mode_height / (output->height_mm / 25.4);
    const double max_y = clampd(mode_height / min_size, 1.0, 3.0);
    const double scale_y = clampd(dpi_y / target_dpi, 1.0, max_y);
    double scale = scale_x < scale_y ? scale_x : scale_y;
    scale = round(100.0 * scale / 5.0) * 5.0 / 100.0;
    if (scale < 1.20) return 1.0;
    const double integer = round(scale);
    if (fabs(integer - scale) < 0.06) scale = integer;
    return scale;
}

// ------------------------------------------------------------- lookup

// The existing on-disk format uses a whitespace-free identity token.
// Normalize both remembered and newly reported IDs in exactly that form,
// otherwise an EDID make/model with spaces stops matching after a restart.
static void write_id(char *dst, size_t size, const char *id) {
    size_t n = 0;
    for (; id[n] && n + 1 < size; n++) {
        dst[n] = (isspace((unsigned char)id[n]) || iscntrl((unsigned char)id[n])) ? '_' : id[n];
    }
    dst[n] = 0;
}

static int find_saved(const struct saved_setup *setup, const char *id) {
    char key[SETUPS_ID_LEN];
    write_id(key, sizeof(key), id);
    int found = -1;
    for (size_t i = 0; i < setup->count; i++) {
        if (strcmp(setup->outputs[i].id, key)) continue;
        // Legacy tokens can collide (e.g. a literal underscore and a space).
        // Never restore one ambiguous identity's settings to another display.
        if (found >= 0) return -1;
        found = (int)i;
    }
    return found;
}

static int find_saved_for_output(const struct saved_setup *setup, const struct setup_output *outputs,
        size_t count, size_t index) {
    char key[SETUPS_ID_LEN], other[SETUPS_ID_LEN];
    write_id(key, sizeof(key), outputs[index].id);
    for (size_t i = 0; i < count; i++) {
        if (i == index) continue;
        write_id(other, sizeof(other), outputs[i].id);
        if (!strcmp(key, other)) return -1;
    }
    return find_saved(setup, outputs[index].id);
}

static bool setup_matches(const struct saved_setup *setup, const struct setup_output *outputs, size_t count,
        bool lid_closed) {
    if (setup->lid_closed != lid_closed || setup->count != count) return false;
    for (size_t i = 0; i < count; i++) {
        if (find_saved_for_output(setup, outputs, count, i) < 0) return false;
    }
    return true;
}

static const struct saved_setup *find_exact(const struct setup_store *store, const struct setup_output *outputs,
        size_t count, bool lid_closed) {
    for (size_t i = 0; i < store->count; i++) {
        if (setup_matches(&store->setups[i], outputs, count, lid_closed)) return &store->setups[i];
    }
    return NULL;
}

// The saved setup that knows the most of these outputs; ties go to the most recent.
static const struct saved_setup *find_partial(const struct setup_store *store, const struct setup_output *outputs,
        size_t count, bool lid_closed) {
    const struct saved_setup *best = NULL;
    size_t best_known = 0;
    for (size_t i = 0; i < store->count; i++) {
        const struct saved_setup *setup = &store->setups[i];
        if (setup->lid_closed != lid_closed) continue;
        size_t known = 0;
        for (size_t j = 0; j < count; j++) {
            if (find_saved_for_output(setup, outputs, count, j) >= 0) known++;
        }
        if (known > best_known) {
            best_known = known;
            best = setup;
        }
    }
    return best;
}

static bool exact_usable(const struct saved_setup *setup, const struct setup_output *outputs, size_t count) {
    // A saved "disabled" for an output that cannot be disabled is not honoured.
    for (size_t i = 0; i < count; i++) {
        const int index = find_saved_for_output(setup, outputs, count, i);
        if (index >= 0 && !setup->outputs[index].state.enabled && !outputs[i].can_disable) return false;
    }
    return true;
}

static bool any_enabled(const struct setup_state *states, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (states[i].enabled) return true;
    }
    return false;
}

static void logical_size(const struct setup_state *state, int *width, int *height) {
    const bool rotated = state->transform == 1 || state->transform == 3 || state->transform == 5 || state->transform == 7;
    const int w = rotated ? state->height : state->width;
    const int h = rotated ? state->width : state->height;
    const double scale = state->scale > 0 ? state->scale : 1.0;
    *width = (int)ceil(w / scale);
    *height = (int)ceil(h / scale);
}

static bool rects_overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

// Lid closed: switch the built-in panel off and close the gap it leaves, unless that would
// overlap another output. After KWin's generateLidClosedConfig.
static bool lid_closed_from_open(const struct setup_output *outputs, size_t count, struct setup_state *states) {
    size_t internal = count;
    for (size_t i = 0; i < count; i++) {
        if (outputs[i].internal) {
            internal = i;
            break;
        }
    }
    if (internal == count) return false;
    if (!states[internal].enabled) return true;
    int iw, ih;
    logical_size(&states[internal], &iw, &ih);
    const int ix = states[internal].x, iy = states[internal].y;
    states[internal].enabled = false;
    if (!any_enabled(states, count)) {
        states[internal].enabled = true;
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (i == internal) continue;
        int x = states[i].x, y = states[i].y;
        if (x >= ix + iw) x -= iw;
        if (y >= iy + ih) y -= ih;
        int w, h;
        logical_size(&states[i], &w, &h);
        bool overlap = false;
        for (size_t j = 0; j < count && !overlap; j++) {
            if (j == i || !states[j].enabled) continue;
            int ow, oh;
            logical_size(&states[j], &ow, &oh);
            overlap = rects_overlap(states[j].x, states[j].y, ow, oh, x, y, w, h);
        }
        if (!overlap) {
            states[i].x = x;
            states[i].y = y;
        }
    }
    return true;
}

static void state_from_saved(const struct setup_output *output, const struct saved_output *saved, struct setup_state *state) {
    *state = saved->state;
    // The saved mode has to still exist.
    bool found = false;
    for (size_t i = 0; i < output->mode_count; i++) {
        if (output->modes[i].width == state->width && output->modes[i].height == state->height
                && output->modes[i].refresh == state->refresh) {
            found = true;
            break;
        }
    }
    if (!found && output->mode_count > 0) {
        const size_t pick = setup_choose_mode(output);
        state->width = output->modes[pick].width;
        state->height = output->modes[pick].height;
        state->refresh = output->modes[pick].refresh;
    }
}

static void generate(const struct setup_store *store, const struct setup_output *outputs, size_t count,
        bool lid_closed, struct setup_state *states) {
    const struct saved_setup *closest = find_partial(store, outputs, count, lid_closed);
    int right_x = 0, right_y = 0, priority = 0;
    // Outputs with saved settings first, then the new ones to the right of everything enabled.
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < count; i++) {
            const int saved = closest ? find_saved_for_output(closest, outputs, count, i) : -1;
            if ((pass == 0) != (saved >= 0)) continue;
            struct setup_state *state = &states[i];
            if (saved >= 0) {
                state_from_saved(&outputs[i], &closest->outputs[saved], state);
                if (priority <= state->priority) priority = state->priority + 1;
            } else {
                memset(state, 0, sizeof(*state));
                const bool enable = !lid_closed || !outputs[i].internal || count == 1;
                state->enabled = enable;
                if (outputs[i].mode_count > 0) {
                    const size_t pick = setup_choose_mode(&outputs[i]);
                    state->width = outputs[i].modes[pick].width;
                    state->height = outputs[i].modes[pick].height;
                    state->refresh = outputs[i].modes[pick].refresh;
                }
                state->scale = setup_choose_scale(&outputs[i], state->width, state->height);
                state->x = right_x;
                state->y = right_y;
                state->priority = priority++;
            }
            if (state->enabled) {
                int w, h;
                logical_size(state, &w, &h);
                const int top_right = state->x + w;
                if (top_right > right_x || (top_right == right_x && state->y < right_y)) {
                    right_x = top_right;
                    right_y = state->y;
                }
            }
        }
    }
    // Never leave the machine without a display.
    if (!any_enabled(states, count) && count > 0) states[0].enabled = true;
}

enum setup_source setup_store_query(const struct setup_store *store, const struct setup_output *outputs,
        size_t count, bool lid_closed, struct setup_state *states) {
    if (count == 0 || count > SETUPS_MAX_OUTPUTS) return SETUP_NONE;
    const struct saved_setup *exact = find_exact(store, outputs, count, lid_closed);
    if (exact && exact_usable(exact, outputs, count)) {
        for (size_t i = 0; i < count; i++) {
            state_from_saved(&outputs[i], &exact->outputs[find_saved_for_output(exact, outputs, count, i)], &states[i]);
        }
        if (any_enabled(states, count)) return SETUP_SAVED;
    }
    if (lid_closed) {
        // With no setup of its own for the closed lid, derive it from the open-lid layout.
        struct setup_state open[SETUPS_MAX_OUTPUTS];
        const struct saved_setup *open_exact = find_exact(store, outputs, count, false);
        if (open_exact && exact_usable(open_exact, outputs, count)) {
            for (size_t i = 0; i < count; i++) {
                state_from_saved(&outputs[i], &open_exact->outputs[find_saved_for_output(open_exact, outputs, count, i)], &open[i]);
            }
        } else {
            generate(store, outputs, count, false, open);
        }
        if (lid_closed_from_open(outputs, count, open)) {
            memcpy(states, open, count * sizeof(*states));
            return SETUP_GENERATED;
        }
    }
    generate(store, outputs, count, lid_closed, states);
    return SETUP_GENERATED;
}

void setup_store_remember(struct setup_store *store, const struct setup_output *outputs,
        const struct setup_state *states, size_t count, bool lid_closed) {
    if (count == 0 || count > SETUPS_MAX_OUTPUTS || !any_enabled(states, count)) return;
    // Replace a setup for the same set, otherwise add at the front and drop the oldest.
    size_t slot = store->count;
    for (size_t i = 0; i < store->count; i++) {
        if (setup_matches(&store->setups[i], outputs, count, lid_closed)) {
            slot = i;
            break;
        }
    }
    if (slot == store->count) {
        if (store->count == SETUPS_MAX_SETUPS) slot = SETUPS_MAX_SETUPS - 1;
        else store->count++;
    }
    memmove(&store->setups[1], &store->setups[0], slot * sizeof(store->setups[0]));
    struct saved_setup *setup = &store->setups[0];
    memset(setup, 0, sizeof(*setup));
    setup->lid_closed = lid_closed;
    setup->count = count;
    for (size_t i = 0; i < count; i++) {
        write_id(setup->outputs[i].id, sizeof(setup->outputs[i].id), outputs[i].id);
        setup->outputs[i].state = states[i];
    }
}

// ------------------------------------------------------------ text form

char *setup_store_serialize(const struct setup_store *store) {
    size_t cap = 256 + store->count * (SETUPS_MAX_OUTPUTS * 220 + 32);
    char *text = malloc(cap);
    if (!text) return NULL;
    size_t used = 0;
    used += (size_t)snprintf(text + used, cap - used, "# Lavender display setups. Written by the compositor.\n");
    for (size_t i = 0; i < store->count; i++) {
        const struct saved_setup *setup = &store->setups[i];
        used += (size_t)snprintf(text + used, cap - used, "setup lid=%d\n", setup->lid_closed ? 1 : 0);
        for (size_t j = 0; j < setup->count; j++) {
            const struct setup_state *s = &setup->outputs[j].state;
            char id[SETUPS_ID_LEN];
            write_id(id, sizeof(id), setup->outputs[j].id);
            used += (size_t)snprintf(text + used, cap - used,
                "output %s enabled=%d pos=%d,%d mode=%dx%d@%d scale=%.5f transform=%d vrr=%u priority=%d\n",
                id, s->enabled ? 1 : 0, s->x, s->y, s->width, s->height, s->refresh, s->scale, s->transform,
                s->vrr, s->priority);
        }
    }
    return text;
}

bool setup_store_parse(struct setup_store *store, const char *text) {
    struct saved_setup *current = NULL;
    store->count = 0;
    char *copy = strdup(text);
    if (!copy) return false;
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        while (*line == ' ') line++;
        if (!*line || *line == '#') continue;
        int lid = 0;
        if (sscanf(line, "setup lid=%d", &lid) == 1) {
            if (store->count == SETUPS_MAX_SETUPS) break;
            current = &store->setups[store->count++];
            memset(current, 0, sizeof(*current));
            current->lid_closed = lid != 0;
            continue;
        }
        char id[SETUPS_ID_LEN];
        int enabled = 0, x = 0, y = 0, w = 0, h = 0, refresh = 0, transform = 0, priority = 0;
        unsigned vrr = 0;
        double scale = 1;
        if (current && current->count < SETUPS_MAX_OUTPUTS
                && sscanf(line, "output %95s enabled=%d pos=%d,%d mode=%dx%d@%d scale=%lf transform=%d vrr=%u priority=%d",
                    id, &enabled, &x, &y, &w, &h, &refresh, &scale, &transform, &vrr, &priority) == 11
                && w > 0 && h > 0 && refresh >= 0 && scale >= 0.1 && scale <= 8 && transform >= 0 && transform <= 7
                && vrr <= 2 && abs(x) < 100000 && abs(y) < 100000) {
            struct saved_output *out = &current->outputs[current->count++];
            snprintf(out->id, sizeof(out->id), "%s", id);
            out->state = (struct setup_state){.enabled = enabled != 0, .x = x, .y = y, .width = w, .height = h,
                .refresh = refresh, .scale = scale, .transform = transform, .vrr = vrr, .priority = priority};
        }
        // Anything else is ignored: the file is data, never instructions.
    }
    free(copy);
    // Drop empty or all-disabled setups.
    size_t kept = 0;
    for (size_t i = 0; i < store->count; i++) {
        bool enabled = false;
        for (size_t j = 0; j < store->setups[i].count; j++) enabled |= store->setups[i].outputs[j].state.enabled;
        if (store->setups[i].count > 0 && enabled) store->setups[kept++] = store->setups[i];
    }
    store->count = kept;
    return true;
}

// ------------------------------------------------------------ identity and restore (tracker #1040, item 03)

void setup_disambiguate(struct setup_output *outputs, const char *const *connectors, size_t count) {
    if (!outputs || !connectors || count > SETUPS_MAX_OUTPUTS) return;
    char original[SETUPS_MAX_OUTPUTS][SETUPS_ID_LEN];
    for (size_t i = 0; i < count; i++) write_id(original[i], sizeof(original[i]), outputs[i].id);
    for (size_t i = 0; i < count; i++) {
        if (!connectors[i] || !connectors[i][0] || !strcmp(outputs[i].id, connectors[i])) continue;
        bool shared = false;
        for (size_t j = 0; j < count && !shared; j++) shared = j != i && !strcmp(original[i], original[j]);
        if (!shared) continue;
        char id[SETUPS_ID_LEN];
        snprintf(id, sizeof(id), "%.*s@%s", (int)(sizeof(id) / 2), original[i], connectors[i]);
        snprintf(outputs[i].id, sizeof(outputs[i].id), "%s", id);
    }
}

bool setup_restore_fallback(struct setup_state *wanted, const struct setup_state *current, size_t count, int attempt) {
    if (attempt == 0) return true;
    if (attempt != 1 || !wanted || !current) return false;
    for (size_t i = 0; i < count; i++) {
        if (current[i].width > 0 && current[i].height > 0) {
            wanted[i].width = current[i].width;
            wanted[i].height = current[i].height;
            wanted[i].refresh = current[i].refresh;
        }
    }
    return true;
}
