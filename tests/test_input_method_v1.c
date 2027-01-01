// Lifecycle test for the zwp_input_method_v1 module: who may bind, activation
// with content type and serial, surrounding text, requests reaching the host,
// and deactivation.

#include "harness.h"

#include "input-method-unstable-v1-client-protocol.h"
#include "input_method_v1.h"

static struct wl_client *keyboard_server_side;
static struct input_method_v1 *module;

static struct wl_client *authorized(void *data) {
    (void)data;
    return keyboard_server_side;
}

static bool filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    (void)data;
    bool visible = false;
    if (input_method_v1_filter_global(module, client, global, &visible)) {
        return visible;
    }
    return true;
}

struct host_seen {
    uint32_t commit_serial;
    char committed[64], preedit[64];
    int deleted_index;
    uint32_t deleted_length, sym;
    int closed;
    // tracker #1017, piece G
    int grabbed;
    int32_t preedit_cursor;
    uint32_t style_index, style_length, style, key, key_state, mods_depressed, mods_group;
};

static void on_commit(void *data, uint32_t serial, const char *text) {
    struct host_seen *seen = data;
    seen->commit_serial = serial;
    snprintf(seen->committed, sizeof(seen->committed), "%s", text);
}

static void on_preedit(void *data, uint32_t serial, const char *text, const char *commit) {
    (void)serial;
    (void)commit;
    struct host_seen *seen = data;
    snprintf(seen->preedit, sizeof(seen->preedit), "%s", text);
}

static void on_delete(void *data, int32_t index, uint32_t length) {
    struct host_seen *seen = data;
    seen->deleted_index = index;
    seen->deleted_length = length;
}

static void on_keysym(void *data, uint32_t serial, uint32_t time, uint32_t sym, uint32_t state, uint32_t modifiers) {
    (void)serial; (void)time; (void)state; (void)modifiers;
    struct host_seen *seen = data;
    seen->sym = sym;
}

static void on_closed(void *data) {
    struct host_seen *seen = data;
    seen->closed++;
}

static void on_grabbed(void *data) {
    struct host_seen *seen = data;
    seen->grabbed++;
}

static void on_preedit_cursor(void *data, int32_t index) {
    struct host_seen *seen = data;
    seen->preedit_cursor = index;
}

static void on_preedit_styling(void *data, uint32_t index, uint32_t length, uint32_t style) {
    struct host_seen *seen = data;
    seen->style_index = index;
    seen->style_length = length;
    seen->style = style;
}

static void on_key(void *data, uint32_t serial, uint32_t time, uint32_t key, uint32_t state) {
    (void)serial; (void)time;
    struct host_seen *seen = data;
    seen->key = key;
    seen->key_state = state;
}

static void on_modifiers(void *data, uint32_t serial, uint32_t depressed, uint32_t latched, uint32_t locked,
        uint32_t group) {
    (void)serial; (void)latched; (void)locked;
    struct host_seen *seen = data;
    seen->mods_depressed = depressed;
    seen->mods_group = group;
}

// The input method's side of a keyboard grab.
struct grab_seen {
    int keymaps, keys, modifiers;
    uint32_t keymap_size, key, state, depressed;
};

static void grab_keymap(void *data, struct wl_keyboard *keyboard, uint32_t format, int32_t fd, uint32_t size) {
    (void)keyboard; (void)format;
    struct grab_seen *seen = data;
    seen->keymaps++;
    seen->keymap_size = size;
    close(fd);
}

static void grab_enter(void *data, struct wl_keyboard *keyboard, uint32_t serial, struct wl_surface *surface,
        struct wl_array *keys) {
    (void)data; (void)keyboard; (void)serial; (void)surface; (void)keys;
}

static void grab_leave(void *data, struct wl_keyboard *keyboard, uint32_t serial, struct wl_surface *surface) {
    (void)data; (void)keyboard; (void)serial; (void)surface;
}

static void grab_key(void *data, struct wl_keyboard *keyboard, uint32_t serial, uint32_t time, uint32_t key,
        uint32_t state) {
    (void)keyboard; (void)serial; (void)time;
    struct grab_seen *seen = data;
    seen->keys++;
    seen->key = key;
    seen->state = state;
}

static void grab_modifiers(void *data, struct wl_keyboard *keyboard, uint32_t serial, uint32_t depressed,
        uint32_t latched, uint32_t locked, uint32_t group) {
    (void)keyboard; (void)serial; (void)latched; (void)locked; (void)group;
    struct grab_seen *seen = data;
    seen->modifiers++;
    seen->depressed = depressed;
}

static const struct wl_keyboard_listener grab_listener = {
    .keymap = grab_keymap,
    .enter = grab_enter,
    .leave = grab_leave,
    .key = grab_key,
    .modifiers = grab_modifiers,
};

struct client_seen {
    struct zwp_input_method_context_v1 *context;
    int activated, deactivated;
    uint32_t hint, purpose, serial;
    char surrounding[64];
};

static void ctx_surrounding(void *data, struct zwp_input_method_context_v1 *context, const char *text,
        uint32_t cursor, uint32_t anchor) {
    (void)context; (void)cursor; (void)anchor;
    struct client_seen *seen = data;
    snprintf(seen->surrounding, sizeof(seen->surrounding), "%s", text);
}

static void ctx_reset(void *data, struct zwp_input_method_context_v1 *context) {
    (void)data; (void)context;
}

static void ctx_content_type(void *data, struct zwp_input_method_context_v1 *context, uint32_t hint,
        uint32_t purpose) {
    (void)context;
    struct client_seen *seen = data;
    seen->hint = hint;
    seen->purpose = purpose;
}

static void ctx_invoke_action(void *data, struct zwp_input_method_context_v1 *context, uint32_t button,
        uint32_t index) {
    (void)data; (void)context; (void)button; (void)index;
}

static void ctx_commit_state(void *data, struct zwp_input_method_context_v1 *context, uint32_t serial) {
    (void)context;
    struct client_seen *seen = data;
    seen->serial = serial;
}

static void ctx_language(void *data, struct zwp_input_method_context_v1 *context, const char *language) {
    (void)data; (void)context; (void)language;
}

static const struct zwp_input_method_context_v1_listener context_listener = {
    .surrounding_text = ctx_surrounding,
    .reset = ctx_reset,
    .content_type = ctx_content_type,
    .invoke_action = ctx_invoke_action,
    .commit_state = ctx_commit_state,
    .preferred_language = ctx_language,
};

static void method_activate(void *data, struct zwp_input_method_v1 *method, struct zwp_input_method_context_v1 *id) {
    (void)method;
    struct client_seen *seen = data;
    seen->context = id;
    seen->activated++;
    zwp_input_method_context_v1_add_listener(id, &context_listener, seen);
}

static void method_deactivate(void *data, struct zwp_input_method_v1 *method,
        struct zwp_input_method_context_v1 *context) {
    (void)method;
    struct client_seen *seen = data;
    seen->deactivated++;
    zwp_input_method_context_v1_destroy(context);
    seen->context = NULL;
}

static const struct zwp_input_method_v1_listener method_listener = {
    .activate = method_activate,
    .deactivate = method_deactivate,
};

int main(void) {
    harness_start();
    struct host_seen host_seen = {0};
    const struct input_method_v1_host host = {
        .data = &host_seen,
        .authorized_client = authorized,
        .commit_string = on_commit,
        .preedit_string = on_preedit,
        .delete_surrounding_text = on_delete,
        .keysym = on_keysym,
        .context_closed = on_closed,
        .preedit_cursor = on_preedit_cursor,
        .preedit_styling = on_preedit_styling,
        .keyboard_grabbed = on_grabbed,
        .key = on_key,
        .modifiers = on_modifiers,
    };
    module = input_method_v1_create(harness_display, &host);
    REQUIRE(module != NULL);
    wl_display_set_global_filter(harness_display, filter, NULL);

    struct harness_client *stranger = harness_connect(NULL);
    struct harness_client *keyboard = harness_connect(&keyboard_server_side);
    CHECK(harness_find(stranger, "zwp_input_method_v1") == NULL);
    CHECK(harness_find(keyboard, "zwp_input_method_v1") != NULL);

    // Nothing to activate before the input method has bound.
    CHECK(!input_method_v1_activate(module, 0, 0, 1));

    struct client_seen seen = {0};
    struct zwp_input_method_v1 *method = harness_bind(keyboard, &zwp_input_method_v1_interface, 1);
    REQUIRE(method != NULL);
    zwp_input_method_v1_add_listener(method, &method_listener, &seen);
    harness_pump();
    CHECK(input_method_v1_has_client(module) && !input_method_v1_active(module));

    CHECK(input_method_v1_activate(module, 0x5, 0x3, 7));
    CHECK(!input_method_v1_activate(module, 0, 0, 8)); // one context at a time
    harness_pump();
    CHECK(seen.activated == 1 && seen.context != NULL && input_method_v1_active(module));
    CHECK(seen.hint == 0x5 && seen.purpose == 0x3 && seen.serial == 7);

    input_method_v1_update(module, "hello", 5, 5, 9);
    harness_pump();
    CHECK(!strcmp(seen.surrounding, "hello") && seen.serial == 9);

    // Requests from the input method reach the host.
    zwp_input_method_context_v1_commit_string(seen.context, 9, "typed");
    zwp_input_method_context_v1_preedit_string(seen.context, 9, "pre", "pre");
    zwp_input_method_context_v1_delete_surrounding_text(seen.context, -2, 2);
    zwp_input_method_context_v1_keysym(seen.context, 9, 1, 0xff0d, 1, 0);
    harness_pump();
    CHECK(host_seen.commit_serial == 9 && !strcmp(host_seen.committed, "typed"));
    CHECK(!strcmp(host_seen.preedit, "pre"));
    CHECK(host_seen.deleted_index == -2 && host_seen.deleted_length == 2 && host_seen.sym == 0xff0d);

    // fcitx5 and ibus (tracker #1017, piece G): preedit cursor and styling reach the host.
    zwp_input_method_context_v1_preedit_cursor(seen.context, 2);
    zwp_input_method_context_v1_preedit_styling(seen.context, 2, 3, 4);
    harness_pump();
    CHECK(host_seen.preedit_cursor == 2 && host_seen.style_index == 2 && host_seen.style_length == 3
        && host_seen.style == 4);

    // The keyboard grab: nothing goes anywhere before it exists.
    CHECK(!input_method_v1_grabbing(module));
    input_method_v1_grab_key(module, 1, 1, 30, 1);
    struct grab_seen grab_seen = {0};
    struct wl_keyboard *grab = zwp_input_method_context_v1_grab_keyboard(seen.context);
    REQUIRE(grab != NULL);
    wl_keyboard_add_listener(grab, &grab_listener, &grab_seen);
    harness_pump();
    CHECK(host_seen.grabbed == 1 && input_method_v1_grabbing(module));
    // The host sends the keymap, modifiers and keys; repeat info needs wl_keyboard v4, the grab is v1.
    int keymap_fds[2];
    REQUIRE(pipe(keymap_fds) == 0);
    input_method_v1_grab_keymap(module, keymap_fds[0], 1234);
    input_method_v1_grab_repeat_info(module, 25, 600);
    input_method_v1_grab_modifiers(module, 2, 0x1, 0, 0, 0);
    input_method_v1_grab_key(module, 3, 10, 30, 1);
    harness_pump();
    close(keymap_fds[0]);
    close(keymap_fds[1]);
    CHECK(grab_seen.keymaps == 1 && grab_seen.keymap_size == 1234);
    CHECK(grab_seen.modifiers == 1 && grab_seen.depressed == 0x1);
    CHECK(grab_seen.keys == 1 && grab_seen.key == 30 && grab_seen.state == 1);
    // What the input method passes on reaches the host.
    zwp_input_method_context_v1_key(seen.context, 9, 11, 31, 0);
    zwp_input_method_context_v1_modifiers(seen.context, 9, 0x4, 0, 0, 1);
    harness_pump();
    CHECK(host_seen.key == 31 && host_seen.key_state == 0 && host_seen.mods_depressed == 0x4
        && host_seen.mods_group == 1);
    // Reset goes to the context.
    input_method_v1_reset(module);
    harness_pump();

    // The compositor ends the activation; that is not reported as the client closing it.
    input_method_v1_deactivate(module);
    harness_pump();
    CHECK(seen.deactivated == 1 && !input_method_v1_active(module) && host_seen.closed == 0);
    // The grab went with its context: keys stop reaching it.
    CHECK(!input_method_v1_grabbing(module));
    input_method_v1_grab_key(module, 4, 12, 32, 1);
    harness_pump();
    CHECK(grab_seen.keys == 1);
    // A v1 wl_keyboard has no release request; the proxy just goes.
    wl_keyboard_destroy(grab);

    // A new activation, closed by the input method itself.
    CHECK(input_method_v1_activate(module, 0, 0, 10));
    harness_pump();
    CHECK(seen.activated == 2 && seen.context != NULL);
    // A grab of the new context; a second grab_keyboard replaces it.
    struct wl_keyboard *second = zwp_input_method_context_v1_grab_keyboard(seen.context);
    struct wl_keyboard *third = zwp_input_method_context_v1_grab_keyboard(seen.context);
    harness_pump();
    CHECK(host_seen.grabbed == 3 && input_method_v1_grabbing(module));
    zwp_input_method_context_v1_destroy(seen.context);
    seen.context = NULL;
    harness_pump();
    CHECK(host_seen.closed == 1 && !input_method_v1_active(module) && !input_method_v1_grabbing(module));
    wl_keyboard_destroy(second);
    wl_keyboard_destroy(third);

    const int result = harness_finish("input-method-v1");
    input_method_v1_destroy(module);
    return result;
}
