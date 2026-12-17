#pragma once

#include <stdbool.h>
#include <stdio.h>
#include <stddef.h>
#include <wayland-server-protocol.h>

struct output_config;

struct output_settings {
    int x, y;
    int priority;
    float scale;
    int mode_width, mode_height, mode_refresh;
    bool disabled, has_transform;
    enum wl_output_transform transform;
};

struct output_config *output_config_load(void);
void output_config_destroy(struct output_config *config);
const struct output_settings *output_config_lookup(const struct output_config *config, const char *name);
const char *output_config_primary(char *storage, size_t capacity);
// Opens ${XDG_CONFIG_HOME:-$HOME/.config}/mytop/NAME for reading; NULL when absent.
FILE *mytop_config_open(const char *name);
// Replaces ${XDG_CONFIG_HOME:-$HOME/.config}/mytop/NAME with TEXT (write to a temporary file, then rename).
bool mytop_config_write(const char *name, const char *text);

// Scale for a display that has no saved setting, after KWin: the pixel density
// of the panel (from its physical size and mode) against 96 dpi, rounded to a
// quarter and kept between 1 and 3. An external monitor stays at 1 unless it is
// denser than 150 dpi. Unknown physical size gives 1.
float mytop_recommended_scale(int width_mm, int height_mm, int width_px, int height_px, bool internal);
