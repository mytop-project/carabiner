// The interactive screenshot pick (tracker #1040, item 01): window and screen picks, cancels, the held-button rule and
// the timeout, on two screens side by side.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "screenshot_pick.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static const struct shot_screen screens[] = {
    {"HEADLESS-1", {0, 0, 1280, 720}, 1.0},
    {"HEADLESS-2", {1280, 0, 640, 480}, 2.0},
};

static int window_a, window_b;

static struct shot_pick_point at(double x, double y, void *window, struct shot_rect box) {
    return (struct shot_pick_point){x, y, window, box};
}

static void click(struct shot_pick *pick, enum shot_pick_button button, struct shot_pick_point point) {
    shot_pick_button(pick, button, true, &point);
    shot_pick_button(pick, button, false, &point);
}

static void test_window_pick(void) {
    struct shot_pick pick;
    CHECK(shot_pick_begin(&pick, SHOT_PICK_WINDOW, screens, 2, 0, 1000));
    CHECK(shot_pick_active(&pick));
    const struct shot_rect box_a = {100, 100, 400, 300};
    struct shot_pick_point point = at(200, 200, &window_a, box_a);
    CHECK(shot_pick_hover(&pick, &point));
    CHECK(pick.hover.any && pick.hover.window == &window_a);
    CHECK(!shot_pick_hover(&pick, &point)); // same target: no redraw
    // A window spanning both screens is picked as a window, not as a screen.
    const struct shot_rect box_b = {1100, 50, 400, 300};
    point = at(1300, 100, &window_b, box_b);
    CHECK(shot_pick_hover(&pick, &point));
    click(&pick, SHOT_PICK_BUTTON_LEFT, point);
    CHECK(pick.state == SHOT_PICK_PICKED);
    CHECK(pick.result.window == &window_b && pick.result.screen == SIZE_MAX);
    CHECK(pick.result.box.x == 1100 && pick.result.box.width == 400);
    // Nothing more happens once picked.
    click(&pick, SHOT_PICK_BUTTON_RIGHT, point);
    CHECK(pick.state == SHOT_PICK_PICKED);
}

static void test_window_pick_on_nothing(void) {
    struct shot_pick pick;
    CHECK(shot_pick_begin(&pick, SHOT_PICK_WINDOW, screens, 2, 0, 0));
    click(&pick, SHOT_PICK_BUTTON_LEFT, at(10, 10, NULL, (struct shot_rect){0}));
    CHECK(pick.state == SHOT_PICK_ACTIVE); // empty spot: still waiting
    struct shot_pick_point key_point = at(150, 150, &window_a, (struct shot_rect){100, 100, 200, 200});
    CHECK(shot_pick_key(&pick, SHOT_PICK_KEY_ACCEPT, &key_point) == SHOT_PICK_PICKED);
    CHECK(pick.result.window == &window_a);
}

static void test_screen_pick_second_output(void) {
    struct shot_pick pick;
    CHECK(shot_pick_begin(&pick, SHOT_PICK_SCREEN, screens, 2, 0, 0));
    struct shot_pick_point point = at(1500, 200, &window_a, (struct shot_rect){1400, 100, 100, 100});
    CHECK(shot_pick_hover(&pick, &point));
    CHECK(pick.hover.screen == 1);
    CHECK(strcmp(shot_pick_screen_name(&pick, &pick.hover), "HEADLESS-2") == 0);
    // Between screens (below the shorter one) there is nothing to pick.
    click(&pick, SHOT_PICK_BUTTON_LEFT, at(1500, 600, NULL, (struct shot_rect){0}));
    CHECK(pick.state == SHOT_PICK_ACTIVE);
    click(&pick, SHOT_PICK_BUTTON_LEFT, point);
    CHECK(pick.state == SHOT_PICK_PICKED);
    CHECK(pick.result.screen == 1 && pick.result.window == NULL);
    CHECK(strcmp(shot_pick_screen_name(&pick, &pick.result), "HEADLESS-2") == 0);
    CHECK(pick.result.box.x == 1280 && pick.result.box.width == 640 && pick.result.box.height == 480);
}

static void test_cancels(void) {
    struct shot_pick pick;
    const struct shot_pick_point point = at(200, 200, &window_a, (struct shot_rect){100, 100, 400, 300});
    CHECK(shot_pick_begin(&pick, SHOT_PICK_WINDOW, screens, 2, 0, 0));
    CHECK(shot_pick_key(&pick, SHOT_PICK_KEY_CANCEL, &point) == SHOT_PICK_CANCELLED);
    CHECK(!pick.result.any);

    CHECK(shot_pick_begin(&pick, SHOT_PICK_WINDOW, screens, 2, 0, 0));
    click(&pick, SHOT_PICK_BUTTON_RIGHT, point);
    CHECK(pick.state == SHOT_PICK_CANCELLED);

    CHECK(shot_pick_begin(&pick, SHOT_PICK_SCREEN, screens, 2, 0, 5000));
    CHECK(shot_pick_tick(&pick, 5000 + SHOT_PICK_TIMEOUT_MS - 1) == SHOT_PICK_ACTIVE);
    CHECK(shot_pick_tick(&pick, 5000 + SHOT_PICK_TIMEOUT_MS) == SHOT_PICK_CANCELLED);

    CHECK(shot_pick_begin(&pick, SHOT_PICK_SCREEN, screens, 2, 0, 0));
    shot_pick_cancel(&pick); // lock, caller gone, prompt, shutdown
    CHECK(pick.state == SHOT_PICK_CANCELLED);
    click(&pick, SHOT_PICK_BUTTON_LEFT, point);
    CHECK(pick.state == SHOT_PICK_CANCELLED);

    // A middle click neither picks nor cancels; other keys do nothing.
    CHECK(shot_pick_begin(&pick, SHOT_PICK_WINDOW, screens, 2, 0, 0));
    click(&pick, SHOT_PICK_BUTTON_MIDDLE, point);
    CHECK(shot_pick_key(&pick, SHOT_PICK_KEY_OTHER, &point) == SHOT_PICK_ACTIVE);
}

static void test_held_buttons(void) {
    struct shot_pick pick;
    const struct shot_pick_point point = at(200, 200, &window_a, (struct shot_rect){100, 100, 400, 300});
    // The click that asked for the capture is still down: its release picks nothing.
    CHECK(shot_pick_begin(&pick, SHOT_PICK_WINDOW, screens, 2, 1u << SHOT_PICK_BUTTON_LEFT, 0));
    CHECK(shot_pick_button(&pick, SHOT_PICK_BUTTON_LEFT, false, &point) == SHOT_PICK_ACTIVE);
    // A fresh click does.
    click(&pick, SHOT_PICK_BUTTON_LEFT, point);
    CHECK(pick.state == SHOT_PICK_PICKED);

    // A held right button released does not cancel either.
    CHECK(shot_pick_begin(&pick, SHOT_PICK_WINDOW, screens, 2, 1u << SHOT_PICK_BUTTON_RIGHT, 0));
    CHECK(shot_pick_button(&pick, SHOT_PICK_BUTTON_RIGHT, false, &point) == SHOT_PICK_ACTIVE);

    // A release while another button is still down does nothing; the last release decides.
    CHECK(shot_pick_begin(&pick, SHOT_PICK_WINDOW, screens, 2, 0, 0));
    shot_pick_button(&pick, SHOT_PICK_BUTTON_LEFT, true, &point);
    shot_pick_button(&pick, SHOT_PICK_BUTTON_MIDDLE, true, &point);
    CHECK(shot_pick_button(&pick, SHOT_PICK_BUTTON_LEFT, false, &point) == SHOT_PICK_ACTIVE);
    CHECK(shot_pick_button(&pick, SHOT_PICK_BUTTON_MIDDLE, false, &point) == SHOT_PICK_ACTIVE);
}

static void test_begin_refusals(void) {
    struct shot_pick pick;
    CHECK(!shot_pick_begin(&pick, (enum shot_pick_kind)2, screens, 2, 0, 0));
    CHECK(pick.state == SHOT_PICK_CANCELLED);
    CHECK(!shot_pick_begin(&pick, SHOT_PICK_SCREEN, screens, 0, 0, 0));
    const struct shot_screen empty[] = {{"OFF", {0, 0, 0, 0}, 1.0}};
    CHECK(!shot_pick_begin(&pick, SHOT_PICK_SCREEN, empty, 1, 0, 0));
}

static void test_banner(void) {
    char text[256];
    shot_pick_banner(SHOT_PICK_WINDOW, "/usr/bin/spectacle", text, sizeof(text));
    CHECK(strcmp(text, "Click a window to capture it for /usr/bin/spectacle. Esc or right-click cancels.") == 0);
    shot_pick_banner(SHOT_PICK_SCREEN, "", text, sizeof(text));
    CHECK(strstr(text, "Click a screen") == text && strstr(text, "an unknown program"));
}

int main(void) {
    test_window_pick();
    test_window_pick_on_nothing();
    test_screen_pick_second_output();
    test_cancels();
    test_held_buttons();
    test_begin_refusals();
    test_banner();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("screenshot pick: all checks passed");
    return 0;
}
