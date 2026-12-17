// Parser tests for the pointer settings file (docs/input-config.md). The
// libinput side is exercised on real hardware; this checks the file format.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "input_config.h"
#include "output_config.h"

static int failures;
#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

int main(void) {
    struct input_config c;
    input_config_defaults(&c);
    CHECK(c.touchpad.tap == INPUT_ON);
    CHECK(c.touchpad.natural_scroll == INPUT_UNSET);
    CHECK(c.pointer.tap == INPUT_UNSET);
    CHECK(!c.touchpad.has_accel);

    // A normal file: comments, both classes, later lines override earlier ones.
    CHECK(input_config_parse(&c,
        "# my laptop\n"
        "touchpad tap=off natural-scroll=on accel=0.35 accel-profile=adaptive\n"
        "touchpad scroll=two-finger click=fingers disable-while-typing=on  # trailing\n"
        "pointer accel=-0.5 accel-profile=flat left-handed=yes middle-emulation=1\n"
        "touchpad tap=on\n") == 0);
    CHECK(c.touchpad.tap == INPUT_ON);
    CHECK(c.touchpad.natural_scroll == INPUT_ON);
    CHECK(c.touchpad.has_accel && c.touchpad.accel > 0.34 && c.touchpad.accel < 0.36);
    CHECK(c.touchpad.accel_profile == INPUT_ACCEL_ADAPTIVE);
    CHECK(c.touchpad.scroll_method == INPUT_SCROLL_TWO_FINGER);
    CHECK(c.touchpad.click_method == INPUT_CLICK_FINGERS);
    CHECK(c.touchpad.disable_while_typing == INPUT_ON);
    CHECK(c.pointer.has_accel && c.pointer.accel < -0.49 && c.pointer.accel > -0.51);
    CHECK(c.pointer.accel_profile == INPUT_ACCEL_FLAT);
    CHECK(c.pointer.left_handed == INPUT_ON);
    CHECK(c.pointer.middle_emulation == INPUT_ON);
    CHECK(c.pointer.natural_scroll == INPUT_UNSET);

    // Bad input is skipped and counted, and never disturbs good entries.
    input_config_defaults(&c);
    CHECK(input_config_parse(&c,
        "keyboard tap=on\n"            // unknown class
        "touchpad tap=maybe\n"         // bad bool
        "touchpad accel=2\n"           // out of range
        "touchpad accel=nan\n"
        "touchpad accel=\n"
        "touchpad bogus=on\n"
        "touchpad =on\n"
        "touchpad natural-scroll\n"    // no value
        "touchpad scroll=sideways click=triangle accel-profile=fast\n"
        "touchpad natural-scroll=on\n") == 11);
    CHECK(c.touchpad.tap == INPUT_ON);
    CHECK(!c.touchpad.has_accel);
    CHECK(c.touchpad.natural_scroll == INPUT_ON);
    CHECK(c.touchpad.scroll_method == INPUT_SCROLL_UNSET);

    // Windows line endings, blank lines, no trailing newline, an overlong line.
    input_config_defaults(&c);
    CHECK(input_config_parse(&c, "\r\n\r\ntouchpad natural-scroll=on\r\n\npointer left-handed=on") == 0);
    CHECK(c.touchpad.natural_scroll == INPUT_ON && c.pointer.left_handed == INPUT_ON);
    char *long_line = malloc(2000);
    memset(long_line, 'a', 1999);
    long_line[1999] = '\0';
    char *text = malloc(2100);
    snprintf(text, 2100, "touchpad %s=on\ntouchpad tap=off\n", long_line);
    input_config_defaults(&c);
    CHECK(input_config_parse(&c, text) == 1);
    CHECK(c.touchpad.tap == INPUT_OFF);
    free(text);
    free(long_line);
    CHECK(input_config_parse(&c, "") == 0);
    // Laptop panels target 125 dpi. External monitors use a separate target.
    CHECK(mytop_recommended_scale(286, 179, 2560, 1600, true) == 1.80f);
    CHECK(mytop_recommended_scale(286, 179, 1920, 1200, true) == 1.35f);
    // External outputs keep at least 800 logical pixels; 1200 / 800 caps this at 1.50.
    CHECK(mytop_recommended_scale(286, 179, 1920, 1200, false) == 1.50f);
    CHECK(mytop_recommended_scale(527, 296, 1920, 1080, false) == 1.0f);      // 24" monitor
    CHECK(mytop_recommended_scale(597, 336, 3840, 2160, false) == 1.70f);   // dense external 27" 4K
    CHECK(mytop_recommended_scale(0, 0, 1920, 1080, true) == 1.0f);           // size unknown
    CHECK(mytop_recommended_scale(344, 194, 1366, 768, true) == 1.0f);        // low density 15.6"
    CHECK(mytop_recommended_scale(344, 215, 3840, 2400, true) == 2.25f);

    if (failures) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    return 0;
}
