#pragma once

#include <stdbool.h>
#include <stdint.h>

// Last-resort battery protection for sessions where Power Devil is not
// running. Power Devil warns at a low level and hibernates or suspends at a
// critical level; with it missing, a laptop simply runs flat. This module is
// the policy without the compositor: reading the same settings Power Devil
// uses (`[BatteryManagement]` in powerdevilrc), reading the battery from sysfs,
// and deciding when to warn and when to act.

#define BATTERY_GUARD_DEFAULT_LOW 10
#define BATTERY_GUARD_DEFAULT_CRITICAL 5
// Seconds between the critical warning and the action, so the person can plug in.
#define BATTERY_GUARD_GRACE_SECONDS 30

// Power Devil's PowerButtonAction values.
enum battery_guard_action {
    BATTERY_ACTION_AUTO = -1,
    BATTERY_ACTION_NONE = 0,
    BATTERY_ACTION_SLEEP = 1,
    BATTERY_ACTION_HIBERNATE = 2,
    BATTERY_ACTION_SHUTDOWN = 8,
};

struct battery_guard_config {
    int low_level, critical_level;
    int action;    // enum battery_guard_action or any other value Power Devil allows, treated as none
};

enum battery_guard_event {
    BATTERY_EVENT_NONE,
    BATTERY_EVENT_LOW,        // show the low battery warning
    BATTERY_EVENT_CRITICAL,   // show the critical warning; the action follows after the grace period
    BATTERY_EVENT_ACT,        // carry out the critical action now
};

struct battery_guard_state {
    bool low_shown, critical_shown;
    int64_t critical_since;   // seconds, valid while critical_shown
};

struct battery_reading {
    bool present;             // a system battery exists
    int percent;
    bool discharging;         // on battery power
};

void battery_guard_default_config(struct battery_guard_config *config);
// Reads `[BatteryManagement]`; unknown or missing keys keep the current values.
void battery_guard_parse_config(const char *text, struct battery_guard_config *config);
// Reads every system battery under `root` (normally /sys/class/power_supply).
// The reading is the lowest percentage; discharging is true only when no mains
// supply is online and at least one battery reports Discharging.
struct battery_reading battery_guard_read(const char *root);
enum battery_guard_event battery_guard_step(struct battery_guard_state *state,
    const struct battery_guard_config *config, struct battery_reading reading, int64_t now_seconds);
