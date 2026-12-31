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

static void test_unknown_refresh_roundtrip(void) {
    // wlroots headless and some nested outputs expose their real current
    // dimensions with an unknown refresh of zero. The compositor writes
    // exactly that; restarting must not discard the chosen scale.
    struct setup_output output = {.can_disable = true};
    snprintf(output.id, sizeof(output.id), "HEADLESS-1");
    add_mode(&output, 1280, 720, 0, true);
    struct setup_store *store = setup_store_create();
    struct setup_state state;
    CHECK(setup_store_query(store, &output, 1, false, &state) == SETUP_GENERATED);
    state.scale = 1.75;
    setup_store_remember(store, &output, &state, 1, false);
    char *text = setup_store_serialize(store);
    CHECK(text && strstr(text, "mode=1280x720@0 scale=1.75000"));
    struct setup_store *loaded = setup_store_create();
    CHECK(setup_store_parse(loaded, text));
    struct setup_state restored;
    CHECK(setup_store_query(loaded, &output, 1, false, &restored) == SETUP_SAVED);
    CHECK(restored.refresh == 0 && fabs(restored.scale - 1.75) < 0.0001);
    free(text);
    setup_store_destroy(loaded);
    setup_store_destroy(store);
}

static void test_ambiguous_legacy_identity(void) {
    // The old text format cannot distinguish these two EDID spellings.
    // A unique saved entry must not be applied to both live monitors.
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {monitor("MODEL A"), monitor("MODEL_A")};
    struct setup_state saved, restored[2];
    setup_store_query(store, outputs, 1, false, &saved);
    saved.scale = 1.75;
    setup_store_remember(store, outputs, &saved, 1, false);
    CHECK(setup_store_query(store, outputs, 2, false, restored) == SETUP_GENERATED);
    CHECK(restored[0].scale == 1.0 && restored[1].scale == 1.0);
    const char *ambiguous = "setup lid=0\n"
        "output MODEL_A enabled=1 pos=0,0 mode=1920x1080@60000 scale=1.25 transform=0 vrr=0 priority=0\n"
        "output MODEL_A enabled=1 pos=0,0 mode=1920x1080@60000 scale=1.75 transform=0 vrr=0 priority=1\n";
    CHECK(setup_store_parse(store, ambiguous));
    CHECK(setup_store_query(store, outputs, 1, false, &saved) == SETUP_GENERATED);
    CHECK(saved.scale == 1.0);
    setup_store_destroy(store);
}

static void test_text_roundtrip_and_limits(void) {
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {monitor("LG Electronics-Ultra HD-1234"), monitor("DELL Monitor-AB 123")};
    struct setup_state states[2];
    setup_store_query(store, outputs, 2, false, states);
    states[0].scale = 1.25;
    states[1].scale = 1.75;
    states[1].x = -1920;
    setup_store_remember(store, outputs, states, 2, false);
    char *text = setup_store_serialize(store);
    CHECK(text && strstr(text, "LG_Electronics-Ultra_HD-1234"));
    CHECK(text && strstr(text, "DELL_Monitor-AB_123"));
    struct setup_store *loaded = setup_store_create();
    CHECK(setup_store_parse(loaded, text));
    // The compositor reads raw EDID descriptions afresh after a restart.
    // Their spaces must still match the existing on-disk token format.
    struct setup_output reordered[2] = {outputs[1], outputs[0]};
    struct setup_state restored[2];
    CHECK(setup_store_query(loaded, reordered, 2, false, restored) == SETUP_SAVED);
    CHECK(fabs(restored[0].scale - 1.75) < 0.0001 && restored[0].x == -1920);
    CHECK(fabs(restored[1].scale - 1.25) < 0.0001);
    char *again = setup_store_serialize(loaded);
    CHECK(again && !strcmp(text, again));
    free(text);
    free(again);
    // Garbage and hostile lines are ignored, and a setup that disables everything is dropped.
    const char *bad = "rm -rf /\nsetup lid=0\noutput X enabled=0 pos=0,0 mode=1x1@1 scale=1 transform=0 vrr=0 priority=0\n"
        "output Y enabled=1 pos=999999999,0 mode=10x10@1 scale=1 transform=0 vrr=0 priority=0\n"
        "setup lid=0\noutput Z enabled=1 pos=0,0 mode=800x600@60000 scale=99 transform=0 vrr=0 priority=0\n"
        "setup lid=0\noutput NEG enabled=1 pos=0,0 mode=800x600@-1 scale=2 transform=0 vrr=0 priority=0\n";
    struct setup_store *hostile = setup_store_create();
    CHECK(setup_store_parse(hostile, bad));
    char *none = setup_store_serialize(hostile);
    CHECK(none && !strstr(none, "setup lid"));
    free(none);
    setup_store_destroy(hostile);
    setup_store_destroy(loaded);
    setup_store_destroy(store);
}

// Tracker #1040, item 03: identity of identical monitors, monitors moved between connectors, a display unplugged and
// plugged back, and the restore ladder.
static void test_identical_monitors(void) {
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {monitor("DELL-U2720Q-"), monitor("DELL-U2720Q-")};
    const char *connectors[2] = {"DP-1", "DP-2"};
    setup_disambiguate(outputs, connectors, 2);
    CHECK(!strcmp(outputs[0].id, "DELL-U2720Q-@DP-1") && !strcmp(outputs[1].id, "DELL-U2720Q-@DP-2"));
    struct setup_state states[2], back[2];
    CHECK(setup_store_query(store, outputs, 2, false, states) == SETUP_GENERATED);
    states[1].x = -1920;
    states[1].scale = 1.25;
    setup_store_remember(store, outputs, states, 2, false);
    // Before, the shared identity made both ambiguous and the layout never came back.
    CHECK(setup_store_query(store, outputs, 2, false, back) == SETUP_SAVED);
    CHECK(back[1].x == -1920 && fabs(back[1].scale - 1.25) < 0.0001 && back[0].x != -1920);
    // Remembering again replaces the same setup instead of piling up copies.
    char *text = setup_store_serialize(store);
    setup_store_remember(store, outputs, back, 2, false);
    char *again = setup_store_serialize(store);
    CHECK(text && again && !strcmp(text, again));
    free(text);
    free(again);
    // One of them alone keeps the plain EDID identity, so its own saved layouts keep matching.
    struct setup_output one[1] = {monitor("DELL-U2720Q-")};
    setup_disambiguate(one, connectors, 1);
    CHECK(!strcmp(one[0].id, "DELL-U2720Q-"));
    // Outputs without an EDID are known by their connector already.
    struct setup_output bare[2] = {monitor("HEADLESS-1"), monitor("HEADLESS-2")};
    const char *bare_connectors[2] = {"HEADLESS-1", "HEADLESS-2"};
    setup_disambiguate(bare, bare_connectors, 2);
    CHECK(!strcmp(bare[0].id, "HEADLESS-1") && !strcmp(bare[1].id, "HEADLESS-2"));
    setup_store_destroy(store);
}

static void test_reordered_connectors(void) {
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {monitor("DELL-AAA-111"), monitor("LG-BBB-222")};
    const char *connectors[2] = {"DP-1", "DP-2"};
    setup_disambiguate(outputs, connectors, 2);
    struct setup_state states[2];
    setup_store_query(store, outputs, 2, false, states);
    states[0].x = 1920; // the Dell on the right
    states[1].x = 0;
    states[1].priority = 0;
    states[0].priority = 1;
    setup_store_remember(store, outputs, states, 2, false);
    // The cables swapped: the connectors report the monitors the other way round.
    struct setup_output swapped[2] = {monitor("LG-BBB-222"), monitor("DELL-AAA-111")};
    setup_disambiguate(swapped, connectors, 2);
    struct setup_state back[2];
    CHECK(setup_store_query(store, swapped, 2, false, back) == SETUP_SAVED);
    CHECK(back[0].x == 0 && back[0].priority == 0);   // the LG, wherever it is plugged in
    CHECK(back[1].x == 1920 && back[1].priority == 1); // the Dell
    setup_store_destroy(store);
}

static void test_unplug_and_return(void) {
    struct setup_store *store = setup_store_create();
    struct setup_output outputs[2] = {laptop(), monitor("DELL-123")};
    struct setup_state states[2];
    setup_store_query(store, outputs, 2, false, states);
    states[1].x = -1920;
    setup_store_remember(store, outputs, states, 2, false);
    // Unplugged: the laptop alone is placed on its own and stays on.
    struct setup_state alone[1];
    CHECK(setup_store_query(store, outputs, 1, false, alone) == SETUP_GENERATED);
    CHECK(alone[0].enabled && alone[0].x == states[0].x);
    // Plugged back: the saved pair returns as it was.
    struct setup_state back[2];
    CHECK(setup_store_query(store, outputs, 2, false, back) == SETUP_SAVED);
    CHECK(back[1].x == -1920 && back[1].enabled);
    setup_store_destroy(store);
}

static void test_restore_fallback(void) {
    struct setup_state wanted[2] = {
        {.enabled = true, .x = 0, .width = 1920, .height = 1200, .refresh = 60000, .scale = 1.5},
        {.enabled = true, .x = 1280, .width = 3840, .height = 2160, .refresh = 30000, .scale = 2.0},
    };
    const struct setup_state current[2] = {
        {.enabled = true, .x = 0, .width = 1920, .height = 1200, .refresh = 60000, .scale = 1.0},
        {.enabled = true, .x = 0, .width = 1920, .height = 1080, .refresh = 60000, .scale = 1.0},
    };
    CHECK(setup_restore_fallback(wanted, current, 2, 0));
    CHECK(wanted[1].width == 3840 && wanted[1].refresh == 30000); // the saved layout as it is
    CHECK(setup_restore_fallback(wanted, current, 2, 1));
    CHECK(wanted[1].width == 1920 && wanted[1].height == 1080 && wanted[1].refresh == 60000);
    CHECK(wanted[1].x == 1280 && fabs(wanted[1].scale - 2.0) < 0.0001); // the rest still applies
    CHECK(!setup_restore_fallback(wanted, current, 2, 2));
}

int main(void) {
    test_identical_monitors();
    test_reordered_connectors();
    test_unplug_and_return();
    test_restore_fallback();
    test_mode_choice();
    test_scale_choice();
    test_generate_places_right();
    test_remember_and_restore();
    test_lid_closed();
    test_unknown_refresh_roundtrip();
    test_ambiguous_legacy_identity();
    test_text_roundtrip_and_limits();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("output setups: all checks passed\n");
    return 0;
}
