#pragma once

// Pointer device settings from ${XDG_CONFIG_HOME:-$HOME/.config}/mytop/input.
// The file format is specified in docs/input-config.md. Every field is
// tri-state: UNSET leaves the device at its libinput default.

#include <stdbool.h>

struct wlr_input_device;

enum input_tri { INPUT_UNSET = -1, INPUT_OFF = 0, INPUT_ON = 1 };

enum input_accel_profile { INPUT_ACCEL_UNSET = 0, INPUT_ACCEL_FLAT, INPUT_ACCEL_ADAPTIVE };
enum input_scroll_method { INPUT_SCROLL_UNSET = 0, INPUT_SCROLL_NONE, INPUT_SCROLL_TWO_FINGER,
    INPUT_SCROLL_EDGE, INPUT_SCROLL_BUTTON };
enum input_click_method { INPUT_CLICK_UNSET = 0, INPUT_CLICK_AREAS, INPUT_CLICK_FINGERS };

struct input_class_settings {
    enum input_tri tap, natural_scroll, disable_while_typing, left_handed, middle_emulation,
        disable_with_mouse;
    bool has_accel;
    double accel; // -1.0 to 1.0
    enum input_accel_profile accel_profile;
    enum input_scroll_method scroll_method;
    enum input_click_method click_method;
};

struct input_config {
    struct input_class_settings touchpad, pointer;
};

// Defaults used when there is no file: tap-to-click on for touchpads, everything
// else left to libinput.
void input_config_defaults(struct input_config *config);
// Applies the text on top of the current contents of CONFIG. Malformed lines
// and values are skipped and counted; the return value is the skipped count.
int input_config_parse(struct input_config *config, const char *text);
// Defaults plus the user's file, if any.
void input_config_load(struct input_config *config);
// Applies the class that matches HANDLE (touchpad or pointer). Does nothing
// for other devices and when built without libinput.
void input_config_apply(const struct input_config *config, struct wlr_input_device *handle);
