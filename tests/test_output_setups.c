#include "output_setups.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static void add_mode(struct setup_output *o, int w, int h, int hz_milli, bool preferred) {
    o->modes[o->mode_count++] = (struct setup_mode){w, h, hz_milli, preferred};
}

static struct setup_output laptop(void) {
    struct setup_output o = {.internal = true, .can_disable = true, .width_mm = 286, .height_mm = 179, .laptop_lid = true};
    snprintf(o.id, sizeof(o.id), "LAPTOP-PANEL");
    add_mode(&o, 1920, 1200, 60000, true);
    add_mode(&o, 1920, 1200, 48000, false);
    add_mode(&o, 1280, 800, 60000, false);
    return o;
}

static struct setup_output monitor(const char *id) {
    struct setup_output o = {.can_disable = true, .width_mm = 527, .height_mm = 296};
    snprintf(o.id, sizeof(o.id), "%s", id);
    add_mode(&o, 3840, 2160, 30000, false);
    add_mode(&o, 1920, 1080, 60000, true);
    add_mode(&o, 1920, 1080, 144000, false);
    add_mode(&o, 1280, 720, 60000, false);
    return o;
}

static void test_mode_choice(void) {
    struct setup_output o = monitor("M");
    const size_t pick = setup_choose_mode(&o);
    // The native size at its best refresh, not the bigger 30 Hz mode.
    CHECK(o.modes[pick].width == 1920 && o.modes[pick].refresh == 144000);
    struct setup_output slow = {.can_disable = true};
    snprintf(slow.id, sizeof(slow.id), "S");
    add_mode(&slow, 1024, 768, 30000, true);
    add_mode(&slow, 800, 600, 60000, false);
    CHECK(setup_choose_mode(&slow) == 1);   // preferred is below 50 Hz: take the biggest usable mode
}

static void test_scale_choice(void) {
    struct setup_output l = laptop();
    CHECK(fabs(setup_choose_scale(&l, 1920, 1200) - 1.35) < 0.001);
    struct setup_output m = monitor("M");
    CHECK(setup_choose_scale(&m, 1920, 1080) == 1.0);
    struct setup_output unknown = monitor("U");
    unknown.width_mm = unknown.height_mm = 0;
    CHECK(setup_choose_scale(&unknown, 3840, 2160) == 1.0);
    struct setup_output dense = laptop();
    dense.width_mm = 344;
    dense.height_mm = 215;
    CHECK(setup_choose_scale(&dense, 3840, 2400) >= 2.0);
}

static void test_generate_places_right(void) {
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {laptop(), monitor("DELL-123")};
    struct setup_state states[2];
    CHECK(setup_store_query(store, outputs, 2, false, states) == SETUP_GENERATED);
    CHECK(states[0].enabled && states[1].enabled);
    CHECK(states[0].x == 0 && states[0].priority == 0);
    int w = (int)ceil(states[0].width / states[0].scale);
    CHECK(states[1].x == w);
    CHECK(states[1].priority == 1);
    setup_store_destroy(store);
}

static void test_remember_and_restore(void) {
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {laptop(), monitor("DELL-123")};
    struct setup_state states[2];
    setup_store_query(store, outputs, 2, false, states);
    states[1].x = -1920;       // the user put the monitor on the left
    states[1].scale = 1.25;
    setup_store_remember(store, outputs, states, 2, false);
    struct setup_state back[2];
    CHECK(setup_store_query(store, outputs, 2, false, back) == SETUP_SAVED);
    CHECK(back[1].x == -1920 && fabs(back[1].scale - 1.25) < 0.0001);
    // The laptop alone is a different setup.
    struct setup_state alone[1];
    CHECK(setup_store_query(store, outputs, 1, false, alone) == SETUP_GENERATED);
    // A third monitor keeps what is known about the other two.
    struct setup_output three[3] = {outputs[0], outputs[1], monitor("OTHER-9")};
    struct setup_state out3[3];
    CHECK(setup_store_query(store, three, 3, false, out3) == SETUP_GENERATED);
    CHECK(out3[1].x == -1920 && fabs(out3[1].scale - 1.25) < 0.0001);
    CHECK(out3[2].x >= out3[0].x);
    setup_store_destroy(store);
}

static void test_lid_closed(void) {
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {laptop(), monitor("DELL-123")};
    struct setup_state open[2], closed[2];
    setup_store_query(store, outputs, 2, false, open);
    setup_store_remember(store, outputs, open, 2, false);
    CHECK(setup_store_query(store, outputs, 2, true, closed) == SETUP_GENERATED);
    CHECK(!closed[0].enabled && closed[1].enabled);
    CHECK(closed[1].x == 0);   // the gap the panel left is closed
    // The lid alone: the panel stays on, there is nothing else to show.
    struct setup_state lone[1];
    setup_store_query(store, outputs, 1, true, lone);
    CHECK(lone[0].enabled);
    // A saved closed-lid setup wins.
    closed[1].x = 40;
    setup_store_remember(store, outputs, closed, 2, true);
    struct setup_state again[2];
    CHECK(setup_store_query(store, outputs, 2, true, again) == SETUP_SAVED);
    CHECK(again[1].x == 40 && !again[0].enabled);
    setup_store_destroy(store);
}

static void test_text_roundtrip_and_limits(void) {
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {laptop(), monitor("DELL 123")};
    struct setup_state states[2];
    setup_store_query(store, outputs, 2, false, states);
    setup_store_remember(store, outputs, states, 2, false);
    char *text = setup_store_serialize(store);
    CHECK(text && strstr(text, "DELL_123"));
    struct setup_store *loaded = setup_store_create();
    CHECK(setup_store_parse(loaded, text));
    char *again = setup_store_serialize(loaded);
    CHECK(again && !strcmp(text, again));
    free(text);
    free(again);
    // Garbage and hostile lines are ignored, and a setup that disables everything is dropped.
    const char *bad = "rm -rf /\nsetup lid=0\noutput X enabled=0 pos=0,0 mode=1x1@1 scale=1 transform=0 vrr=0 priority=0\n"
        "output Y enabled=1 pos=999999999,0 mode=10x10@1 scale=1 transform=0 vrr=0 priority=0\n"
        "setup lid=0\noutput Z enabled=1 pos=0,0 mode=800x600@60000 scale=99 transform=0 vrr=0 priority=0\n";
    struct setup_store *hostile = setup_store_create();
    CHECK(setup_store_parse(hostile, bad));
    char *none = setup_store_serialize(hostile);
    CHECK(none && !strstr(none, "setup lid"));
    free(none);
    setup_store_destroy(hostile);
    setup_store_destroy(loaded);
    setup_store_destroy(store);
}

int main(void) {
    test_mode_choice();
    test_scale_choice();
    test_generate_places_right();
    test_remember_and_restore();
    test_lid_closed();
    test_text_roundtrip_and_limits();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("output setups: all checks passed\n");
    return 0;
}
