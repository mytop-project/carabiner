// SPDX-License-Identifier: GPL-3.0-only
// org_kde_plasma_activation_feedback: only the shell sees it; a start reaches the shell as an activation with
// the app id, and finish sends finished.
#include "harness.h"
#include "activation_feedback.h"
#include "plasma-activation-feedback-client-protocol.h"

static struct wl_client *shell_client;
static struct activation_feedback *module;

static struct wl_client *authorized(void *data) {
    (void)data;
    return shell_client;
}

static bool filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    (void)data;
    bool visible = false;
    return !activation_feedback_filter_global(module, client, global, &visible) || visible;
}

struct seen {
    struct org_kde_plasma_activation *activation;
    char app_id[64];
    int finished;
};

static struct seen seen;

static void on_app_id(void *data, struct org_kde_plasma_activation *activation, const char *app_id) {
    (void)activation;
    struct seen *s = data;
    snprintf(s->app_id, sizeof(s->app_id), "%s", app_id);
}

static void on_finished(void *data, struct org_kde_plasma_activation *activation) {
    (void)activation;
    struct seen *s = data;
    s->finished++;
}

static const struct org_kde_plasma_activation_listener activation_listener = {
    .app_id = on_app_id,
    .finished = on_finished,
};

static void on_activation(void *data, struct org_kde_plasma_activation_feedback *feedback,
        struct org_kde_plasma_activation *activation) {
    (void)feedback;
    struct seen *s = data;
    s->activation = activation;
    org_kde_plasma_activation_add_listener(activation, &activation_listener, s);
}

static const struct org_kde_plasma_activation_feedback_listener feedback_listener = {
    .activation = on_activation,
};

int main(void) {
    harness_start();
    const struct activation_feedback_host host = {.authorized_client = authorized};
    module = activation_feedback_create(harness_display, &host);
    REQUIRE(module != NULL);
    wl_display_set_global_filter(harness_display, filter, NULL);

    // Nobody bound: nothing to announce.
    CHECK(activation_feedback_start(module, "org.kde.dolphin") == 0);

    struct harness_client *shell = harness_connect(&shell_client);
    struct harness_client *ordinary = harness_connect(NULL);
    const struct harness_global *global = harness_find(shell, "org_kde_plasma_activation_feedback");
    CHECK(global && global->version == 1);
    CHECK(harness_find(ordinary, "org_kde_plasma_activation_feedback") == NULL);

    struct org_kde_plasma_activation_feedback *feedback =
        harness_bind(shell, &org_kde_plasma_activation_feedback_interface, 1);
    REQUIRE(feedback != NULL);
    org_kde_plasma_activation_feedback_add_listener(feedback, &feedback_listener, &seen);
    harness_pump();

    CHECK(activation_feedback_start(module, "") == 0);
    const uint32_t id = activation_feedback_start(module, "org.kde.dolphin");
    CHECK(id != 0);
    harness_pump();
    CHECK(seen.activation != NULL);
    CHECK(strcmp(seen.app_id, "org.kde.dolphin") == 0);
    CHECK(seen.finished == 0);

    activation_feedback_finish(module, id);
    harness_pump();
    CHECK(seen.finished == 1);
    // Finishing twice, or an unknown id, does nothing.
    activation_feedback_finish(module, id);
    activation_feedback_finish(module, 12345);
    harness_pump();
    CHECK(seen.finished == 1);

    // The shell destroys its activation object; a later start still works.
    org_kde_plasma_activation_destroy(seen.activation);
    seen = (struct seen){0};
    const uint32_t second = activation_feedback_start(module, "org.kde.konsole");
    harness_pump();
    CHECK(second != 0 && second != id);
    CHECK(strcmp(seen.app_id, "org.kde.konsole") == 0);
    org_kde_plasma_activation_destroy(seen.activation);
    harness_pump();
    // The object is gone before the finish: no crash, no event to a dead object.
    activation_feedback_finish(module, second);
    harness_pump();

    const int result = harness_finish("Plasma activation feedback");
    wl_display_set_global_filter(harness_display, NULL, NULL);
    activation_feedback_destroy(module);
    wl_display_destroy(harness_display);
    return result;
}
