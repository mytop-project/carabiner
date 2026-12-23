// Orientation names from iio-sensor-proxy map to the same rotations KWin uses.

#include <stdio.h>
#include <wayland-server-protocol.h>

#include "auto_rotate.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

int main(void) {
    int transform = -1;
    CHECK(auto_rotate_parse("normal", &transform) && transform == WL_OUTPUT_TRANSFORM_NORMAL);
    CHECK(auto_rotate_parse("bottom-up", &transform) && transform == WL_OUTPUT_TRANSFORM_180);
    CHECK(auto_rotate_parse("left-up", &transform) && transform == WL_OUTPUT_TRANSFORM_90);
    CHECK(auto_rotate_parse("right-up", &transform) && transform == WL_OUTPUT_TRANSFORM_270);
    transform = 99;
    CHECK(!auto_rotate_parse("undefined", &transform) && transform == 99);
    CHECK(!auto_rotate_parse("face-up", &transform));
    CHECK(!auto_rotate_parse("", &transform));
    CHECK(!auto_rotate_parse(NULL, &transform));
    // KWin's per-output policy.
    CHECK(!auto_rotate_policy_wants(AUTO_ROTATE_POLICY_NEVER, true));
    CHECK(!auto_rotate_policy_wants(AUTO_ROTATE_POLICY_NEVER, false));
    CHECK(auto_rotate_policy_wants(AUTO_ROTATE_POLICY_IN_TABLET_MODE, true));
    CHECK(!auto_rotate_policy_wants(AUTO_ROTATE_POLICY_IN_TABLET_MODE, false));
    CHECK(auto_rotate_policy_wants(AUTO_ROTATE_POLICY_ALWAYS, false));
    CHECK(!auto_rotate_policy_wants(3, true));
    return failures ? 1 : 0;
}
