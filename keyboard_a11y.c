#include "keyboard_a11y.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "kconfig_file.h"

#define MAX_KEYCODES 768

enum sticky_state { STICKY_NONE, STICKY_LATCHED, STICKY_LOCKED };

struct keyboard_a11y {
    struct keyboard_a11y_settings settings;
    uint32_t masks[KEYBOARD_A11Y_MODIFIERS];
    enum sticky_state sticky[KEYBOARD_A11Y_MODIFIERS];
    unsigned pressed; // modifiers held since their press with no other key in between (m_pressedModifiers)
    bool sticky_turned_off; // StickyKeysAutoOff fired; back on when Settings saves again
    uint32_t last_press[MAX_KEYCODES];
    bool seen[MAX_KEYCODES];
};

static bool kconfig_bool(const char *text, const char *group, const char *key, bool fallback) {
    char value[32];
    if (!text || !kconfig_text_value(text, group, key, value, sizeof(value)) || !*value) return fallback;
    return !strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes") || !strcmp(value, "1");
}

static int kconfig_int(const char *text, const char *group, const char *key, int fallback, int min, int max) {
    char value[32];
    if (!text || !kconfig_text_value(text, group, key, value, sizeof(value)) || !*value) return fallback;
    char *end;
    errno = 0;
    const long number = strtol(value, &end, 10);
    if (errno || end == value || *end || number < min || number > max) return fallback;
    return (int)number;
}

void keyboard_a11y_settings_read(struct keyboard_a11y_settings *s, const char *kaccessrc) {
    memset(s, 0, sizeof(*s));
    s->sticky = kconfig_bool(kaccessrc, "Keyboard", "StickyKeys", false);
    s->sticky_latch = kconfig_bool(kaccessrc, "Keyboard", "StickyKeysLatch", true);
    s->sticky_auto_off = kconfig_bool(kaccessrc, "Keyboard", "StickyKeysAutoOff", false);
    s->sticky_beep = kconfig_bool(kaccessrc, "Keyboard", "StickyKeysBeep", false);
    s->bounce = kconfig_bool(kaccessrc, "Keyboard", "BounceKeys", false);
    s->bounce_delay_ms = kconfig_int(kaccessrc, "Keyboard", "BounceKeysDelay", 500, 0, 60000);
    s->slow = kconfig_bool(kaccessrc, "Keyboard", "SlowKeys", false);
    s->slow_delay_ms = kconfig_int(kaccessrc, "Keyboard", "SlowKeysDelay", 500, 0, 60000);
    s->mouse_keys = kconfig_bool(kaccessrc, "Mouse", "MouseKeys", false);
    s->mk_delay = kconfig_int(kaccessrc, "Mouse", "MKDelay", 160, 0, 60000);
    s->mk_interval = kconfig_int(kaccessrc, "Mouse", "MKInterval", 40, 1, 60000);
    s->mk_time_to_max = kconfig_int(kaccessrc, "Mouse", "MKTimeToMax", 30, 0, 60000);
    s->mk_max_speed = kconfig_int(kaccessrc, "Mouse", "MKMaxSpeed", 30, 0, 60000);
    s->mk_curve = kconfig_int(kaccessrc, "Mouse", "MKCurve", 0, -1000, 1000);
}

struct keyboard_a11y *keyboard_a11y_create(void) {
    struct keyboard_a11y *a11y = calloc(1, sizeof(*a11y));
    if (a11y) keyboard_a11y_settings_read(&a11y->settings, NULL);
    return a11y;
}

void keyboard_a11y_destroy(struct keyboard_a11y *a11y) {
    free(a11y);
}

static bool clear_sticky(struct keyboard_a11y *a11y, bool locks_too) {
    bool changed = false;
    for (int m = 0; m < KEYBOARD_A11Y_MODIFIERS; m++) {
        if (a11y->sticky[m] == STICKY_NONE || (a11y->sticky[m] == STICKY_LOCKED && !locks_too)) continue;
        a11y->sticky[m] = STICKY_NONE;
        changed = true;
    }
    return changed;
}

bool keyboard_a11y_configure(struct keyboard_a11y *a11y, const struct keyboard_a11y_settings *settings) {
    if (!a11y) return false;
    a11y->settings = *settings;
    a11y->sticky_turned_off = false;
    bool changed = false;
    // StickyKeysFilter::loadConfig: no latching drops the locks; sticky keys off drops everything.
    if (!settings->sticky_latch) {
        for (int m = 0; m < KEYBOARD_A11Y_MODIFIERS; m++) {
            if (a11y->sticky[m] == STICKY_LOCKED) {
                a11y->sticky[m] = STICKY_NONE;
                changed = true;
            }
        }
    }
    if (!settings->sticky) {
        changed |= clear_sticky(a11y, true);
        a11y->pressed = 0;
    }
    if (!settings->bounce) memset(a11y->seen, 0, sizeof(a11y->seen));
    return changed;
}

bool keyboard_a11y_reload(struct keyboard_a11y *a11y) {
    if (!a11y) return false;
    char path[4096];
    char *text = NULL;
    if (kconfig_config_path("kaccessrc", path, sizeof(path))) {
        const int fd = open(path, O_RDONLY | O_CLOEXEC);
        struct stat st;
        if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size < 256 * 1024) {
            text = malloc((size_t)st.st_size + 1);
            size_t used = 0;
            while (text && used < (size_t)st.st_size) {
                const ssize_t got = read(fd, text + used, (size_t)st.st_size - used);
                if (got < 0 && errno == EINTR) continue;
                if (got <= 0) break;
                used += (size_t)got;
            }
            if (text) text[used] = '\0';
        }
        if (fd >= 0) close(fd);
    }
    struct keyboard_a11y_settings settings;
    keyboard_a11y_settings_read(&settings, text);
    free(text);
    return keyboard_a11y_configure(a11y, &settings);
}

const struct keyboard_a11y_settings *keyboard_a11y_settings(const struct keyboard_a11y *a11y) {
    return a11y ? &a11y->settings : NULL;
}

void keyboard_a11y_set_masks(struct keyboard_a11y *a11y, const uint32_t masks[KEYBOARD_A11Y_MODIFIERS]) {
    if (a11y) memcpy(a11y->masks, masks, sizeof(a11y->masks));
}

unsigned keyboard_a11y_key(struct keyboard_a11y *a11y, uint32_t keycode, int modifier, bool pressed,
        uint32_t time_msec) {
    if (!a11y) return 0;
    // BounceKeysFilter::keyboardKey: a press too soon after the same key's last press is dropped.
    if (a11y->settings.bounce && pressed && keycode < MAX_KEYCODES) {
        const bool too_soon = a11y->seen[keycode]
            && time_msec - a11y->last_press[keycode] < (uint32_t)a11y->settings.bounce_delay_ms;
        a11y->seen[keycode] = true;
        a11y->last_press[keycode] = time_msec;
        if (too_soon) return KEYBOARD_A11Y_REJECT;
    }
    if (!a11y->settings.sticky || a11y->sticky_turned_off) return 0;
    // StickyKeysFilter::keyboardKey.
    unsigned result = 0;
    if (modifier >= 0 && modifier < KEYBOARD_A11Y_MODIFIERS) {
        const unsigned bit = 1u << modifier;
        if (pressed) {
            a11y->pressed |= bit;
        } else if (a11y->pressed & bit) {
            a11y->pressed &= ~bit;
            if (a11y->sticky[modifier] == STICKY_NONE) {
                a11y->sticky[modifier] = STICKY_LATCHED;
                result |= KEYBOARD_A11Y_CHANGED;
            } else if (a11y->sticky[modifier] == STICKY_LATCHED && a11y->settings.sticky_latch) {
                a11y->sticky[modifier] = STICKY_LOCKED;
                result |= KEYBOARD_A11Y_CHANGED;
            } else if (a11y->sticky[modifier] == STICKY_LOCKED) {
                a11y->sticky[modifier] = STICKY_NONE;
                result |= KEYBOARD_A11Y_CHANGED;
            }
        }
    } else if (pressed) {
        if (a11y->pressed && a11y->settings.sticky_auto_off) {
            // disableStickyKeys: two keys at once turn it off.
            if (clear_sticky(a11y, true)) result |= KEYBOARD_A11Y_CHANGED;
            a11y->pressed = 0;
            a11y->sticky_turned_off = true;
            return result;
        }
        // A key uses up the latches; it also stops a held modifier from latching on release, so shortcuts work.
        for (int m = 0; m < KEYBOARD_A11Y_MODIFIERS; m++) {
            if (a11y->sticky[m] == STICKY_LOCKED) continue;
            if (a11y->sticky[m] == STICKY_LATCHED) result |= KEYBOARD_A11Y_CHANGED;
            a11y->sticky[m] = STICKY_NONE;
            a11y->pressed &= ~(1u << m);
        }
    }
    return result;
}

bool keyboard_a11y_pointer_released(struct keyboard_a11y *a11y) {
    if (!a11y || !a11y->settings.sticky || a11y->sticky_turned_off) return false;
    // StickyKeysFilter::pointerButton: a click uses up the latches.
    bool changed = false;
    for (int m = 0; m < KEYBOARD_A11Y_MODIFIERS; m++) {
        if (a11y->sticky[m] == STICKY_LOCKED) continue;
        if (a11y->sticky[m] == STICKY_LATCHED) changed = true;
        a11y->sticky[m] = STICKY_NONE;
        a11y->pressed &= ~(1u << m);
    }
    return changed;
}

static uint32_t mask_in(const struct keyboard_a11y *a11y, enum sticky_state state) {
    uint32_t mask = 0;
    for (int m = 0; a11y && m < KEYBOARD_A11Y_MODIFIERS; m++) {
        if (a11y->sticky[m] == state) mask |= a11y->masks[m];
    }
    return mask;
}

uint32_t keyboard_a11y_latched(const struct keyboard_a11y *a11y) {
    return mask_in(a11y, STICKY_LATCHED);
}

uint32_t keyboard_a11y_locked(const struct keyboard_a11y *a11y) {
    return mask_in(a11y, STICKY_LOCKED);
}

uint32_t keyboard_a11y_managed(const struct keyboard_a11y *a11y) {
    uint32_t mask = 0;
    for (int m = 0; a11y && m < KEYBOARD_A11Y_MODIFIERS; m++) mask |= a11y->masks[m];
    return mask;
}
