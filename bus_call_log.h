#pragma once

// Logs, once per distinct method, every call a client makes to a well-known
// name this compositor owns. It shows which calls the shell and its helpers
// actually make, including the ones the facade does not implement and so
// answers with an error. Include only where libsystemd is available.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <wlr/util/log.h>

#define BUS_CALL_LOG_MAX 512

struct bus_call_log {
    const char *service; // not owned; must outlive the log
    char *seen[BUS_CALL_LOG_MAX];
    size_t count;
};

static inline int bus_call_log_filter(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct bus_call_log *log = userdata;
    uint8_t type = 0;
    if (sd_bus_message_get_type(m, &type) < 0 || type != SD_BUS_MESSAGE_METHOD_CALL) {
        return 0;
    }
    const char *destination = sd_bus_message_get_destination(m);
    if (!destination || strcmp(destination, log->service)) {
        return 0;
    }
    const char *path = sd_bus_message_get_path(m);
    const char *interface = sd_bus_message_get_interface(m);
    const char *member = sd_bus_message_get_member(m);
    char key[512];
    snprintf(key, sizeof(key), "%s %s %s.%s", log->service, path ? path : "?", interface ? interface : "?",
        member ? member : "?");
    for (size_t i = 0; i < log->count; i++) {
        if (!strcmp(log->seen[i], key)) return 0;
    }
    if (log->count < BUS_CALL_LOG_MAX) {
        char *copy = strdup(key);
        if (copy) log->seen[log->count++] = copy;
    }
    wlr_log(WLR_INFO, "Bus call %s (signature %s)", key, sd_bus_message_get_signature(m, 1));
    return 0;
}

static inline void bus_call_log_init(struct bus_call_log *log, const char *service, sd_bus *bus,
        sd_bus_slot **slot) {
    log->service = service;
    log->count = 0;
    sd_bus_add_filter(bus, slot, bus_call_log_filter, log);
}

static inline void bus_call_log_finish(struct bus_call_log *log) {
    for (size_t i = 0; i < log->count; i++) free(log->seen[i]);
    log->count = 0;
}
