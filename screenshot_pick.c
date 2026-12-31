#include "screenshot_pick.h"

#include <stdio.h>
#include <string.h>

static bool inside(const struct shot_rect *box, double x, double y) {
    return box->width > 0 && box->height > 0 && x >= box->x && y >= box->y && x < (double)box->x + box->width
        && y < (double)box->y + box->height;
}

static struct shot_pick_target target_at(const struct shot_pick *pick, const struct shot_pick_point *point) {
    struct shot_pick_target target = {.screen = SIZE_MAX};
    if (!point) return target;
    if (pick->kind == SHOT_PICK_WINDOW) {
        if (point->window && point->window_box.width > 0 && point->window_box.height > 0) {
            target.any = true;
            target.window = point->window;
            target.box = point->window_box;
        }
        return target;
    }
    for (size_t i = 0; i < pick->screen_count; i++) {
        if (inside(&pick->screens[i].box, point->x, point->y)) {
            target.any = true;
            target.screen = i;
            target.box = pick->screens[i].box;
            return target;
        }
    }
    return target;
}

static bool same_target(const struct shot_pick_target *a, const struct shot_pick_target *b) {
    return a->any == b->any && a->window == b->window && a->screen == b->screen && a->box.x == b->box.x
        && a->box.y == b->box.y && a->box.width == b->box.width && a->box.height == b->box.height;
}

static uint32_t bit(enum shot_pick_button button) {
    return 1u << (unsigned)button;
}

bool shot_pick_begin(struct shot_pick *pick, enum shot_pick_kind kind, const struct shot_screen *screens,
        size_t count, uint32_t held, uint64_t now_ms) {
    memset(pick, 0, sizeof(*pick));
    pick->hover.screen = SIZE_MAX;
    pick->result.screen = SIZE_MAX;
    pick->state = SHOT_PICK_CANCELLED;
    if ((kind != SHOT_PICK_WINDOW && kind != SHOT_PICK_SCREEN) || !screens || count == 0) return false;
    pick->kind = kind;
    for (size_t i = 0; i < count && pick->screen_count < SHOT_MAX_SOURCES; i++) {
        if (screens[i].box.width <= 0 || screens[i].box.height <= 0) continue;
        const size_t n = pick->screen_count++;
        pick->screens[n] = screens[i];
        snprintf(pick->names[n], SHOT_PICK_NAME_MAX, "%s", screens[i].name ? screens[i].name : "");
        pick->screens[n].name = pick->names[n];
    }
    if (pick->screen_count == 0) return false;
    pick->held_at_start = held;
    pick->down = held;
    pick->started_ms = now_ms;
    pick->state = SHOT_PICK_ACTIVE;
    return true;
}

bool shot_pick_active(const struct shot_pick *pick) {
    return pick && pick->state == SHOT_PICK_ACTIVE;
}

bool shot_pick_hover(struct shot_pick *pick, const struct shot_pick_point *point) {
    if (!shot_pick_active(pick)) return false;
    const struct shot_pick_target target = target_at(pick, point);
    if (same_target(&target, &pick->hover)) return false;
    pick->hover = target;
    return true;
}

static enum shot_pick_state accept(struct shot_pick *pick, const struct shot_pick_point *point) {
    const struct shot_pick_target target = target_at(pick, point);
    pick->hover = target;
    if (!target.any) return pick->state; // nothing there: the pick stays up
    pick->result = target;
    pick->state = SHOT_PICK_PICKED;
    return pick->state;
}

enum shot_pick_state shot_pick_button(struct shot_pick *pick, enum shot_pick_button button, bool pressed,
        const struct shot_pick_point *point) {
    if (!shot_pick_active(pick)) return pick ? pick->state : SHOT_PICK_IDLE;
    const uint32_t b = bit(button);
    if (pressed) {
        pick->down |= b;
        pick->pressed_during |= b;
        pick->held_at_start &= ~b;
        return pick->state;
    }
    pick->down &= ~b;
    const bool counts = pick->pressed_during & b;
    pick->pressed_during &= ~b;
    pick->held_at_start &= ~b;
    // A release of a button held before the pick began, or while another button is still down, does nothing.
    if (!counts || pick->down) return pick->state;
    if (button == SHOT_PICK_BUTTON_RIGHT) {
        shot_pick_cancel(pick);
        return pick->state;
    }
    if (button != SHOT_PICK_BUTTON_LEFT) return pick->state;
    return accept(pick, point);
}

enum shot_pick_state shot_pick_key(struct shot_pick *pick, enum shot_pick_key key, const struct shot_pick_point *point) {
    if (!shot_pick_active(pick)) return pick ? pick->state : SHOT_PICK_IDLE;
    if (key == SHOT_PICK_KEY_CANCEL) {
        shot_pick_cancel(pick);
        return pick->state;
    }
    if (key == SHOT_PICK_KEY_ACCEPT) return accept(pick, point);
    return pick->state;
}

enum shot_pick_state shot_pick_tick(struct shot_pick *pick, uint64_t now_ms) {
    if (!shot_pick_active(pick)) return pick ? pick->state : SHOT_PICK_IDLE;
    if (now_ms >= pick->started_ms && now_ms - pick->started_ms >= SHOT_PICK_TIMEOUT_MS) shot_pick_cancel(pick);
    return pick->state;
}

void shot_pick_cancel(struct shot_pick *pick) {
    if (!shot_pick_active(pick)) return;
    pick->state = SHOT_PICK_CANCELLED;
    pick->result = (struct shot_pick_target){.screen = SIZE_MAX};
    pick->hover = (struct shot_pick_target){.screen = SIZE_MAX};
}

const char *shot_pick_screen_name(const struct shot_pick *pick, const struct shot_pick_target *target) {
    if (!pick || !target || !target->any || target->screen >= pick->screen_count) return NULL;
    return pick->names[target->screen];
}

void shot_pick_banner(enum shot_pick_kind kind, const char *caller_exe, char *out, size_t size) {
    if (!out || size == 0) return;
    const char *who = caller_exe && caller_exe[0] ? caller_exe : "an unknown program";
    snprintf(out, size, "Click a %s to capture it for %s. Esc or right-click cancels.",
        kind == SHOT_PICK_SCREEN ? "screen" : "window", who);
}
