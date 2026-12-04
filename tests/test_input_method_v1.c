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

    // The compositor ends the activation; that is not reported as the client closing it.
    input_method_v1_deactivate(module);
    harness_pump();
    CHECK(seen.deactivated == 1 && !input_method_v1_active(module) && host_seen.closed == 0);

    // A new activation, closed by the input method itself.
    CHECK(input_method_v1_activate(module, 0, 0, 10));
    harness_pump();
    CHECK(seen.activated == 2 && seen.context != NULL);
    zwp_input_method_context_v1_destroy(seen.context);
    seen.context = NULL;
    harness_pump();
    CHECK(host_seen.closed == 1 && !input_method_v1_active(module));

    const int result = harness_finish("input-method-v1");
    input_method_v1_destroy(module);
    return result;
}
