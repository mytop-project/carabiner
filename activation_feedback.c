// SPDX-License-Identifier: GPL-3.0-only
/* KDE activation feedback for the shell's task manager. */
#include "activation_feedback.h"
#include "plasma-activation-feedback-server-protocol.h"

#include <stdlib.h>

struct activation_feedback {
    struct wl_global *global;
    struct activation_feedback_host host;
    struct wl_list managers;     // wl_resource links of bound org_kde_plasma_activation_feedback
    struct wl_list activations;  // struct activation.link
    uint32_t next_id;
};

// One startup; one org_kde_plasma_activation resource per bound manager.
struct activation {
    struct wl_list link;
    uint32_t id;
    struct wl_list resources;
};

static void resource_unlink(struct wl_resource *resource) {
    wl_list_remove(wl_resource_get_link(resource));
}

static void activation_destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct org_kde_plasma_activation_interface activation_impl = {
    .destroy = activation_destroy_request,
};

static void manager_destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct org_kde_plasma_activation_feedback_interface manager_impl = {
    .destroy = manager_destroy_request,
};

static void bind_feedback(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct activation_feedback *feedback = data;
    // The global filter already hides it from everyone else; check again for a client that guessed the name.
    if (feedback->host.authorized_client(feedback->host.data) != client) {
        wl_client_post_implementation_error(client, "org_kde_plasma_activation_feedback is for the shell only");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &org_kde_plasma_activation_feedback_interface,
        version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &manager_impl, feedback, resource_unlink);
    wl_list_insert(&feedback->managers, wl_resource_get_link(resource));
}

struct activation_feedback *activation_feedback_create(struct wl_display *display,
        const struct activation_feedback_host *host) {
    struct activation_feedback *feedback = calloc(1, sizeof(*feedback));
    if (!feedback) return NULL;
    feedback->host = *host;
    wl_list_init(&feedback->managers);
    wl_list_init(&feedback->activations);
    feedback->next_id = 1;
    feedback->global = wl_global_create(display, &org_kde_plasma_activation_feedback_interface, 1, feedback,
        bind_feedback);
    if (!feedback->global) {
        free(feedback);
        return NULL;
    }
    return feedback;
}

bool activation_feedback_filter_global(struct activation_feedback *feedback, const struct wl_client *client,
        const struct wl_global *global, bool *visible) {
    if (!feedback || feedback->global != global) return false;
    *visible = feedback->host.authorized_client(feedback->host.data) == client;
    return true;
}

uint32_t activation_feedback_start(struct activation_feedback *feedback, const char *app_id) {
    if (!feedback || !app_id || !*app_id || wl_list_empty(&feedback->managers)) return 0;
    struct activation *activation = calloc(1, sizeof(*activation));
    if (!activation) return 0;
    wl_list_init(&activation->resources);
    struct wl_resource *manager;
    wl_resource_for_each(manager, &feedback->managers) {
        struct wl_resource *resource = wl_resource_create(wl_resource_get_client(manager),
            &org_kde_plasma_activation_interface, wl_resource_get_version(manager), 0);
        if (!resource) {
            wl_client_post_no_memory(wl_resource_get_client(manager));
            continue;
        }
        wl_resource_set_implementation(resource, &activation_impl, NULL, resource_unlink);
        wl_list_insert(&activation->resources, wl_resource_get_link(resource));
        org_kde_plasma_activation_feedback_send_activation(manager, resource);
        org_kde_plasma_activation_send_app_id(resource, app_id);
    }
    if (wl_list_empty(&activation->resources)) {
        free(activation);
        return 0;
    }
    activation->id = feedback->next_id++;
    if (feedback->next_id == 0) feedback->next_id = 1;
    wl_list_insert(&feedback->activations, &activation->link);
    return activation->id;
}

void activation_feedback_finish(struct activation_feedback *feedback, uint32_t id) {
    if (!feedback || id == 0) return;
    struct activation *activation;
    wl_list_for_each(activation, &feedback->activations, link) {
        if (activation->id != id) continue;
        struct wl_resource *resource, *tmp;
        wl_resource_for_each_safe(resource, tmp, &activation->resources) {
            org_kde_plasma_activation_send_finished(resource);
            // The client destroys the object; until then it is no longer ours to track.
            wl_list_remove(wl_resource_get_link(resource));
            wl_list_init(wl_resource_get_link(resource));
        }
        wl_list_remove(&activation->link);
        free(activation);
        return;
    }
}

/* The compositor destroys all clients before releasing this adapter. */
void activation_feedback_destroy(struct activation_feedback *feedback) {
    if (!feedback) return;
    struct activation *activation, *tmp;
    wl_list_for_each_safe(activation, tmp, &feedback->activations, link) {
        wl_list_remove(&activation->link);
        free(activation);
    }
    wl_global_destroy(feedback->global);
    free(feedback);
}
