#include "input_config.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/util/log.h>

#ifdef MYTOP_HAVE_LIBINPUT
#include <libinput.h>
#include <wlr/backend/libinput.h>
#include <wlr/types/wlr_input_device.h>
#endif

#include "output_config.h"

static void reset_class(struct input_class_settings *settings) {
    memset(settings, 0, sizeof(*settings));
    settings->tap = settings->natural_scroll = settings->disable_while_typing = settings->left_handed =
        settings->middle_emulation = settings->disable_with_mouse = INPUT_UNSET;
}

void input_config_defaults(struct input_config *config) {
    reset_class(&config->touchpad);
    reset_class(&config->pointer);
    config->touchpad.tap = INPUT_ON;
}

static bool parse_bool(const char *value, enum input_tri *out) {
    if (!strcmp(value, "on") || !strcmp(value, "true") || !strcmp(value, "yes") || !strcmp(value, "1")) {
        *out = INPUT_ON;
    } else if (!strcmp(value, "off") || !strcmp(value, "false") || !strcmp(value, "no") || !strcmp(value, "0")) {
        *out = INPUT_OFF;
    } else {
        return false;
    }
    return true;
}

static bool parse_field(struct input_class_settings *settings, const char *key, const char *value) {
    if (!strcmp(key, "tap")) {
        return parse_bool(value, &settings->tap);
    } else if (!strcmp(key, "natural-scroll")) {
        return parse_bool(value, &settings->natural_scroll);
    } else if (!strcmp(key, "disable-while-typing")) {
        return parse_bool(value, &settings->disable_while_typing);
    } else if (!strcmp(key, "left-handed")) {
        return parse_bool(value, &settings->left_handed);
    } else if (!strcmp(key, "middle-emulation")) {
        return parse_bool(value, &settings->middle_emulation);
    } else if (!strcmp(key, "disable-with-mouse")) {
        return parse_bool(value, &settings->disable_with_mouse);
    } else if (!strcmp(key, "accel")) {
        char *end;
        errno = 0;
        double speed = strtod(value, &end);
        if (errno || end == value || *end || speed < -1.0 || speed > 1.0 || speed != speed) {
            return false;
        }
        settings->has_accel = true;
        settings->accel = speed;
        return true;
    } else if (!strcmp(key, "accel-profile")) {
        if (!strcmp(value, "flat")) {
            settings->accel_profile = INPUT_ACCEL_FLAT;
        } else if (!strcmp(value, "adaptive")) {
            settings->accel_profile = INPUT_ACCEL_ADAPTIVE;
        } else {
            return false;
        }
        return true;
    } else if (!strcmp(key, "scroll")) {
        if (!strcmp(value, "two-finger")) {
            settings->scroll_method = INPUT_SCROLL_TWO_FINGER;
        } else if (!strcmp(value, "edge")) {
            settings->scroll_method = INPUT_SCROLL_EDGE;
        } else if (!strcmp(value, "button")) {
            settings->scroll_method = INPUT_SCROLL_BUTTON;
        } else if (!strcmp(value, "none")) {
            settings->scroll_method = INPUT_SCROLL_NONE;
        } else {
            return false;
        }
        return true;
    } else if (!strcmp(key, "click")) {
        if (!strcmp(value, "areas")) {
            settings->click_method = INPUT_CLICK_AREAS;
        } else if (!strcmp(value, "fingers")) {
            settings->click_method = INPUT_CLICK_FINGERS;
        } else {
            return false;
        }
        return true;
    }
    return false;
}

int input_config_parse(struct input_config *config, const char *text) {
    int skipped = 0;
    const char *cursor = text;
    while (*cursor) {
        size_t line_length = strcspn(cursor, "\n");
        char line[512];
        bool too_long = line_length >= sizeof(line);
        size_t copy = too_long ? sizeof(line) - 1 : line_length;
        memcpy(line, cursor, copy);
        line[copy] = '\0';
        cursor += line_length + (cursor[line_length] ? 1 : 0);
        char *hash = strchr(line, '#');
        if (hash) {
            *hash = '\0';
        }
        char *save = NULL;
        char *class = strtok_r(line, " \t\r", &save);
        if (!class) {
            continue;
        }
        struct input_class_settings *settings = !strcmp(class, "touchpad") ? &config->touchpad
            : !strcmp(class, "pointer") ? &config->pointer : NULL;
        if (!settings || too_long) {
            skipped++;
            continue;
        }
        for (char *word = strtok_r(NULL, " \t\r", &save); word; word = strtok_r(NULL, " \t\r", &save)) {
            char *equals = strchr(word, '=');
            if (!equals || equals == word) {
                skipped++;
                continue;
            }
            *equals = '\0';
            if (!parse_field(settings, word, equals + 1)) {
                skipped++;
            }
        }
    }
    return skipped;
}

void input_config_load(struct input_config *config) {
    input_config_defaults(config);
    FILE *file = mytop_config_open("input");
    if (!file) {
        return;
    }
    char *text = NULL;
    size_t size = 0, used = 0;
    char chunk[1024];
    size_t got;
    while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0) {
        if (used + got + 1 > 65536) {
            wlr_log(WLR_ERROR, "Mytop input configuration is larger than 64 KiB; ignoring it");
            free(text);
            fclose(file);
            return;
        }
        if (used + got + 1 > size) {
            size = (used + got + 1) * 2;
            char *grown = realloc(text, size);
            if (!grown) {
                free(text);
                fclose(file);
                return;
            }
            text = grown;
        }
        memcpy(text + used, chunk, got);
        used += got;
    }
    fclose(file);
    if (!text) {
        return;
    }
    text[used] = '\0';
    int skipped = input_config_parse(config, text);
    if (skipped) {
        wlr_log(WLR_ERROR, "Mytop input configuration: skipped %d invalid entries", skipped);
    }
    free(text);
}

#ifdef MYTOP_HAVE_LIBINPUT
static void log_failed(const char *what, const char *device, enum libinput_config_status status) {
    if (status != LIBINPUT_CONFIG_STATUS_SUCCESS) {
        wlr_log(WLR_ERROR, "Could not set %s on %s: %s", what, device, libinput_config_status_to_str(status));
    }
}

void input_config_apply(const struct input_config *config, struct wlr_input_device *handle) {
    if (!wlr_input_device_is_libinput(handle)) {
        return;
    }
    struct libinput_device *dev = wlr_libinput_get_device_handle(handle);
    if (!dev || !libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_POINTER)) {
        return;
    }
    const char *name = handle->name ? handle->name : "pointer";
    bool touchpad = libinput_device_config_tap_get_finger_count(dev) > 0;
    const struct input_class_settings *s = touchpad ? &config->touchpad : &config->pointer;

    if (touchpad && s->tap != INPUT_UNSET) {
        log_failed("tap-to-click", name, libinput_device_config_tap_set_enabled(dev,
            s->tap == INPUT_ON ? LIBINPUT_CONFIG_TAP_ENABLED : LIBINPUT_CONFIG_TAP_DISABLED));
    }
    if (s->natural_scroll != INPUT_UNSET && libinput_device_config_scroll_has_natural_scroll(dev)) {
        log_failed("natural scrolling", name,
            libinput_device_config_scroll_set_natural_scroll_enabled(dev, s->natural_scroll == INPUT_ON));
    }
    if (s->has_accel && libinput_device_config_accel_is_available(dev)) {
        log_failed("pointer speed", name, libinput_device_config_accel_set_speed(dev, s->accel));
    }
    if (s->accel_profile != INPUT_ACCEL_UNSET && libinput_device_config_accel_is_available(dev)) {
        enum libinput_config_accel_profile profile = s->accel_profile == INPUT_ACCEL_FLAT
            ? LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT : LIBINPUT_CONFIG_ACCEL_PROFILE_ADAPTIVE;
        if (libinput_device_config_accel_get_profiles(dev) & profile) {
            log_failed("acceleration profile", name, libinput_device_config_accel_set_profile(dev, profile));
        }
    }
    if (s->scroll_method != INPUT_SCROLL_UNSET) {
        enum libinput_config_scroll_method method = s->scroll_method == INPUT_SCROLL_TWO_FINGER
            ? LIBINPUT_CONFIG_SCROLL_2FG : s->scroll_method == INPUT_SCROLL_EDGE
            ? LIBINPUT_CONFIG_SCROLL_EDGE : s->scroll_method == INPUT_SCROLL_BUTTON
            ? LIBINPUT_CONFIG_SCROLL_ON_BUTTON_DOWN : LIBINPUT_CONFIG_SCROLL_NO_SCROLL;
        if (method == LIBINPUT_CONFIG_SCROLL_NO_SCROLL || (libinput_device_config_scroll_get_methods(dev) & method)) {
            log_failed("scroll method", name, libinput_device_config_scroll_set_method(dev, method));
        }
    }
    if (touchpad && s->click_method != INPUT_CLICK_UNSET) {
        enum libinput_config_click_method method = s->click_method == INPUT_CLICK_FINGERS
            ? LIBINPUT_CONFIG_CLICK_METHOD_CLICKFINGER : LIBINPUT_CONFIG_CLICK_METHOD_BUTTON_AREAS;
        if (libinput_device_config_click_get_methods(dev) & method) {
            log_failed("click method", name, libinput_device_config_click_set_method(dev, method));
        }
    }
    if (s->disable_while_typing != INPUT_UNSET && libinput_device_config_dwt_is_available(dev)) {
        log_failed("disable while typing", name, libinput_device_config_dwt_set_enabled(dev,
            s->disable_while_typing == INPUT_ON ? LIBINPUT_CONFIG_DWT_ENABLED : LIBINPUT_CONFIG_DWT_DISABLED));
    }
    if (s->left_handed != INPUT_UNSET && libinput_device_config_left_handed_is_available(dev)) {
        log_failed("left-handed mode", name,
            libinput_device_config_left_handed_set(dev, s->left_handed == INPUT_ON));
    }
    if (s->middle_emulation != INPUT_UNSET && libinput_device_config_middle_emulation_is_available(dev)) {
        log_failed("middle-button emulation", name, libinput_device_config_middle_emulation_set_enabled(dev,
            s->middle_emulation == INPUT_ON ? LIBINPUT_CONFIG_MIDDLE_EMULATION_ENABLED
                                            : LIBINPUT_CONFIG_MIDDLE_EMULATION_DISABLED));
    }
    if (touchpad && s->disable_with_mouse != INPUT_UNSET) {
        uint32_t modes = libinput_device_config_send_events_get_modes(dev);
        if (modes & LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE) {
            log_failed("disable with external mouse", name, libinput_device_config_send_events_set_mode(dev,
                s->disable_with_mouse == INPUT_ON ? LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE
                                                  : LIBINPUT_CONFIG_SEND_EVENTS_ENABLED));
        }
    }
}
#else
void input_config_apply(const struct input_config *config, struct wlr_input_device *handle) {
    (void)config;
    (void)handle;
}
#endif
