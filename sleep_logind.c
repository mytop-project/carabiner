#include "sleep_logind.h"

#include <stdlib.h>
#include <wlr/config.h>
#include <wlr/util/log.h>

#if defined(MYTOP_HAVE_LOGIND) && WLR_HAS_SESSION
#include "sleep_veil.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <systemd/sd-login.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/backend/session.h>
#endif

#if defined(MYTOP_HAVE_LOGIND) && WLR_HAS_SESSION
#define LOGIN1 "org.freedesktop.login1"
#define LOGIN1_PATH "/org/freedesktop/login1"
#define LOGIN1_MANAGER LOGIN1 ".Manager"
#define DBUS "org.freedesktop.DBus"
#define DBUS_PATH "/org/freedesktop/DBus"
#define BUS_RETRY_INITIAL_USEC UINT64_C(1000000)
#define BUS_RETRY_MAX_USEC UINT64_C(16000000)

struct sleep_logind {
    struct server *server;
    struct wlr_session *session;
    struct wl_event_loop *loop;
    struct wl_event_source *bus_source, *timer;
    struct wl_listener active_listener, destroy_listener;
    bool watching_activity;
    sd_bus *bus;
    sd_event *event;
    sd_bus_slot *prepare_slot, *owner_slot, *request;
    int inhibitor;
    char *session_id, *owner;
    bool preparing, veil, owns_seat, delay_known, match_failed;
    bool arm_failure_reported;
    unsigned installed_matches;
    uint64_t reconnect_at_usec, reconnect_delay_usec;
    uint64_t delay_usec, started_usec, retry_usec;
};

static uint64_t monotonic_usec(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint64_t)time.tv_sec * 1000000 + time.tv_nsec / 1000;
}

static void close_inhibitor(struct sleep_logind *sleep) {
    if (sleep->inhibitor >= 0) {
        close(sleep->inhibitor);
        sleep->inhibitor = -1;
    }
}

static bool session_active(struct sleep_logind *sleep) {
    return sleep->session && sleep->session->active && sd_session_is_active(sleep->session_id) > 0;
}

static void prepare(struct sleep_logind *sleep, bool preparing) {
    if (preparing == sleep->preparing) {
        return;
    }
    sleep->preparing = preparing;
    sleep->request = sd_bus_slot_unref(sleep->request);
    if (preparing) {
        sleep->started_usec = monotonic_usec();
        if (session_active(sleep)) {
            sleep->veil = sleep_veil_begin(sleep->server);
        }
        if (!sleep->veil || sleep->inhibitor < 0) {
            wlr_log(WLR_ERROR, "Logind began sleep without an armed Mytop presentation delay");
        }
    } else {
        close_inhibitor(sleep);
        if (sleep->veil) {
            sleep_veil_end(sleep->server);
            sleep->veil = false;
        }
        sleep->retry_usec = 0;
    }
    wl_event_source_timer_update(sleep->timer, 1);
}

static bool is_logind_message(const struct sleep_logind *sleep, sd_bus_message *message) {
    const char *sender = sd_bus_message_get_sender(message);
    return sleep->owner && sender && strcmp(sender, sleep->owner) == 0;
}

static int sleep_signal(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct sleep_logind *sleep = data;
    int preparing;
    if (is_logind_message(sleep, message)
            && sd_bus_message_read(message, "b", &preparing) > 0) {
        prepare(sleep, preparing);
    }
    return 0;
}

static void replace_owner(struct sleep_logind *sleep, const char *owner) {
    char *next = owner[0] == ':' ? strdup(owner) : NULL;
    free(sleep->owner);
    sleep->owner = next;
    sleep->request = sd_bus_slot_unref(sleep->request);
    close_inhibitor(sleep);
    sleep->delay_known = false;
    sleep->retry_usec = 0;
    if (next) {
        sleep->reconnect_delay_usec = BUS_RETRY_INITIAL_USEC;
    }
}

static int owner_signal(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    const char *sender = sd_bus_message_get_sender(message);
    const char *name, *old_owner, *new_owner;
    if (sender && strcmp(sender, DBUS) == 0
            && sd_bus_message_read(message, "sss", &name, &old_owner, &new_owner) > 0
            && strcmp(name, LOGIN1) == 0) {
        replace_owner(data, new_owner);
    }
    return 0;
}

static int owner_reply(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct sleep_logind *sleep = data;
    sleep->request = sd_bus_slot_unref(sleep->request);
    const char *sender = sd_bus_message_get_sender(message);
    const char *owner;
    if (sender && strcmp(sender, DBUS) == 0
            && !sd_bus_message_is_method_error(message, NULL)
            && sd_bus_message_read(message, "s", &owner) > 0) {
        replace_owner(sleep, owner);
    }
    return 0;
}

static void report_unarmed(struct sleep_logind *sleep, const char *reason) {
    if (!sleep->arm_failure_reported) {
        wlr_log(WLR_ERROR, "%s; lock manually before suspending", reason);
        sleep->arm_failure_reported = true;
    }
}

static int inhibitor_reply(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct sleep_logind *sleep = data;
    sleep->request = sd_bus_slot_unref(sleep->request);
    int borrowed;
    if (!sleep->preparing && session_active(sleep) && is_logind_message(sleep, message)
            && !sd_bus_message_is_method_error(message, NULL)
            && sd_bus_message_read(message, "h", &borrowed) > 0) {
        sleep->inhibitor = fcntl(borrowed, F_DUPFD_CLOEXEC, 3);
    }
    if (sleep->inhibitor >= 0) {
        sleep->arm_failure_reported = false;
        wlr_log(WLR_INFO, "Mytop logind sleep delay armed");
    } else if (!sleep->preparing && session_active(sleep)) {
        report_unarmed(sleep, "Could not arm the Mytop logind sleep delay");
    }
    return 0;
}

static int preparing_reply(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct sleep_logind *sleep = data;
    sleep->request = sd_bus_slot_unref(sleep->request);
    int preparing;
    if (!is_logind_message(sleep, message) || sd_bus_message_is_method_error(message, NULL)
            || sd_bus_message_enter_container(message, 'v', "b") <= 0
            || sd_bus_message_read(message, "b", &preparing) <= 0) {
        return 0;
    }
    prepare(sleep, preparing);
    if (!preparing && session_active(sleep)) {
        if (!sleep->delay_known || sleep->delay_usec == 0) {
            report_unarmed(sleep, "Logind did not report a usable Mytop sleep delay");
            return 0;
        }
        if (sd_bus_call_method_async(sleep->bus, &sleep->request, sleep->owner, LOGIN1_PATH,
                LOGIN1_MANAGER, "Inhibit", inhibitor_reply, sleep, "ssss", "sleep",
                "Mytop Env", "Present the session lock before sleep", "delay") < 0) {
            report_unarmed(sleep, "Could not request the Mytop logind sleep delay");
        }
    }
    return 0;
}

static int delay_reply(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct sleep_logind *sleep = data;
    sleep->request = sd_bus_slot_unref(sleep->request);
    if (!is_logind_message(sleep, message)) {
        return 0;
    }
    sleep->delay_known = !sd_bus_message_is_method_error(message, NULL)
        && sd_bus_message_enter_container(message, 'v', "t") > 0
        && sd_bus_message_read(message, "t", &sleep->delay_usec) > 0;
    sd_bus_call_method_async(sleep->bus, &sleep->request, sleep->owner, LOGIN1_PATH,
        "org.freedesktop.DBus.Properties", "Get", preparing_reply, sleep, "ss",
        LOGIN1_MANAGER, "PreparingForSleep");
    return 0;
}

static void close_bus(struct sleep_logind *sleep) {
    replace_owner(sleep, "");
    if (sleep->bus_source) {
        wl_event_source_remove(sleep->bus_source);
        sleep->bus_source = NULL;
    }
    sleep->owner_slot = sd_bus_slot_unref(sleep->owner_slot);
    sleep->prepare_slot = sd_bus_slot_unref(sleep->prepare_slot);
    sleep->bus = sd_bus_close_unref(sleep->bus);
    sleep->event = sd_event_unref(sleep->event);
    sleep->installed_matches = 0;
    sleep->match_failed = false;
    // A missing connection cannot end an in-progress veil.
}

static void schedule_reconnect(struct sleep_logind *sleep) {
    close_bus(sleep);
    sleep->reconnect_at_usec = monotonic_usec() + sleep->reconnect_delay_usec;
    if (sleep->reconnect_delay_usec < BUS_RETRY_MAX_USEC) {
        sleep->reconnect_delay_usec *= 2;
    }
}

static int dispatch_bus(int fd, uint32_t mask, void *data) {
    (void)fd;
    (void)mask;
    struct sleep_logind *sleep = data;
    if (!sleep->bus) {
        return 0;
    }
    int result = 0;
    // Bound dispatch per compositor iteration; the event FD stays readable for remaining work.
    for (int i = 0; i < 16; i++) {
        result = sd_event_run(sleep->event, 0);
        if (result <= 0) {
            break;
        }
    }
    if (sleep->match_failed || (result < 0 && result != -EINTR) || sd_bus_is_open(sleep->bus) <= 0) {
        wlr_log(WLR_ERROR, "System bus unavailable; Mytop will retry the logind sleep delay");
        schedule_reconnect(sleep);
    }
    return 0;
}

static int match_installed(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct sleep_logind *sleep = data;
    const char *sender = sd_bus_message_get_sender(message);
    if (!sender || strcmp(sender, DBUS) != 0 || sd_bus_message_is_method_error(message, NULL)) {
        sleep->match_failed = true;
    } else {
        sleep->installed_matches++;
    }
    return 0;
}

static bool open_bus(struct sleep_logind *sleep) {
    if (sd_event_new(&sleep->event) < 0
            || sd_bus_new(&sleep->bus) < 0
            || sd_bus_set_address(sleep->bus, "unix:path=/run/dbus/system_bus_socket") < 0
            || sd_bus_set_bus_client(sleep->bus, 1) < 0
            || sd_bus_negotiate_fds(sleep->bus, 1) < 0
            || sd_bus_start(sleep->bus) < 0
            || sd_bus_attach_event(sleep->bus, sleep->event, 0) < 0
            || sd_bus_match_signal_async(sleep->bus, &sleep->prepare_slot, LOGIN1, LOGIN1_PATH,
                LOGIN1_MANAGER, "PrepareForSleep", sleep_signal, match_installed, sleep) < 0
            || sd_bus_add_match_async(sleep->bus, &sleep->owner_slot,
                "type='signal',sender='" DBUS "',path='" DBUS_PATH "',interface='" DBUS
                "',member='NameOwnerChanged',arg0='" LOGIN1 "'", owner_signal, match_installed, sleep) < 0) {
        return false;
    }
    sleep->bus_source = wl_event_loop_add_fd(sleep->loop, sd_event_get_fd(sleep->event), WL_EVENT_READABLE,
        dispatch_bus, sleep);
    return sleep->bus_source != NULL;
}

static void seat_activity(struct wl_listener *listener, void *data) {
    (void)data;
    struct sleep_logind *sleep = wl_container_of(listener, sleep, active_listener);
    if (!session_active(sleep)) {
        close_inhibitor(sleep);
        sleep->request = sd_bus_slot_unref(sleep->request);
    }
    sleep->retry_usec = 0;
    wl_event_source_timer_update(sleep->timer, 1);
}

static void seat_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct sleep_logind *sleep = wl_container_of(listener, sleep, destroy_listener);
    wl_list_remove(&sleep->active_listener.link);
    wl_list_remove(&sleep->destroy_listener.link);
    sleep->watching_activity = false;
    sleep->session = NULL;
    close_inhibitor(sleep);
    sleep->request = sd_bus_slot_unref(sleep->request);
}

static int tick(void *data) {
    struct sleep_logind *sleep = data;
    dispatch_bus(0, 0, sleep);
    uint64_t now = monotonic_usec();
    sleep->owns_seat = session_active(sleep);
    if (!sleep->owns_seat) {
        close_inhibitor(sleep);
        sleep->request = sd_bus_slot_unref(sleep->request);
    } else if (sleep->preparing && sleep->inhibitor >= 0) {
        if (!sleep->delay_known || now - sleep->started_usec >= sleep->delay_usec) {
            wlr_log(WLR_ERROR, "Mytop lock presentation was not confirmed within the known sleep delay");
            close_inhibitor(sleep);
        } else if (sleep->veil && sleep_veil_ready(sleep->server)) {
            close_inhibitor(sleep);
        }
    }
    if (sleep->owns_seat && sleep->preparing && !sleep->veil) {
        sleep->veil = sleep_veil_begin(sleep->server);
    }
    if (!sleep->bus && sleep->owns_seat && now >= sleep->reconnect_at_usec && !open_bus(sleep)) {
        wlr_log(WLR_ERROR, "Could not connect to the system bus for the Mytop logind sleep delay");
        schedule_reconnect(sleep);
    }
    if (sleep->bus && sleep->installed_matches == 2 && sleep->owns_seat
            && sleep->inhibitor < 0 && !sleep->request && now >= sleep->retry_usec) {
        sleep->retry_usec = now + 5000000;
        if (sleep->owner) {
            sd_bus_call_method_async(sleep->bus, &sleep->request, sleep->owner, LOGIN1_PATH,
                "org.freedesktop.DBus.Properties", "Get", delay_reply, sleep, "ss",
                LOGIN1_MANAGER, "InhibitDelayMaxUSec");
        } else {
            sd_bus_call_method_async(sleep->bus, &sleep->request, DBUS, DBUS_PATH,
                DBUS, "GetNameOwner", owner_reply, sleep, "s", LOGIN1);
        }
    }
    dispatch_bus(0, 0, sleep);
    wl_event_source_timer_update(sleep->timer, sleep->preparing ? 20 : 200);
    return 0;
}
#endif

void sleep_logind_destroy(struct sleep_logind *sleep) {
#if defined(MYTOP_HAVE_LOGIND) && WLR_HAS_SESSION
    if (!sleep) {
        return;
    }
    close_inhibitor(sleep);
    if (sleep->watching_activity) {
        wl_list_remove(&sleep->active_listener.link);
        wl_list_remove(&sleep->destroy_listener.link);
    }
    if (sleep->timer) {
        wl_event_source_remove(sleep->timer);
    }
    close_bus(sleep);
    free(sleep->session_id);
    free(sleep);
#else
    (void)sleep;
#endif
}

struct sleep_logind *sleep_logind_create(struct wl_event_loop *loop,
        struct wlr_session *session, struct server *server) {
#if defined(MYTOP_HAVE_LOGIND) && WLR_HAS_SESSION
    if (!session) {
        return NULL;
    }
    struct sleep_logind *sleep = calloc(1, sizeof(*sleep));
    if (!sleep) {
        return NULL;
    }
    sleep->inhibitor = -1;
    sleep->server = server;
    sleep->session = session;
    sleep->loop = loop;
    sleep->reconnect_delay_usec = BUS_RETRY_INITIAL_USEC;
    if (sd_pid_get_session(getpid(), &sleep->session_id) < 0) {
        sleep_logind_destroy(sleep);
        return NULL;
    }
    sleep->timer = wl_event_loop_add_timer(loop, tick, sleep);
    if (!sleep->timer || wl_event_source_timer_update(sleep->timer, 1) < 0) {
        sleep_logind_destroy(sleep);
        return NULL;
    }
    sleep->active_listener.notify = seat_activity;
    wl_signal_add(&session->events.active, &sleep->active_listener);
    sleep->destroy_listener.notify = seat_destroyed;
    wl_signal_add(&session->events.destroy, &sleep->destroy_listener);
    sleep->watching_activity = true;
    return sleep;
#else
    (void)loop;
    (void)session;
    (void)server;
    return NULL;
#endif
}
