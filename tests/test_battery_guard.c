#include "../battery_guard.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *dir, const char *file, const char *text) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    FILE *f = fopen(path, "w");
    assert(f);
    fputs(text, f);
    fclose(f);
}

static void supply(const char *root, const char *name, const char *type, const char *key, const char *value) {
    char dir[512];
    snprintf(dir, sizeof(dir), "%s/%s", root, name);
    mkdir(dir, 0755);
    put(dir, "type", type);
    if (key) put(dir, key, value);
}

int main(void) {
    struct battery_guard_config config;
    battery_guard_default_config(&config);
    assert(config.low_level == 10 && config.critical_level == 5 && config.action == BATTERY_ACTION_AUTO);
    battery_guard_parse_config("[General]\nBatteryLowLevel=40\n[BatteryManagement]\nBatteryLowLevel=15\nBatteryCriticalLevel=7\nBatteryCriticalAction=1\n", &config);
    assert(config.low_level == 15 && config.critical_level == 7 && config.action == 1);
    battery_guard_parse_config("[BatteryManagement]\nBatteryCriticalLevel=50\n", &config);
    assert(config.critical_level == 15);   // never above the low level

    char root[] = "/tmp/battery-guard-XXXXXX";
    assert(mkdtemp(root));
    struct battery_reading r = battery_guard_read(root);
    assert(!r.present);
    supply(root, "BAT0", "Battery", "capacity", "42");
    put(root, "BAT0/status", "Discharging");
    r = battery_guard_read(root);
    assert(r.present && r.percent == 42 && r.discharging);
    supply(root, "hidpp", "Battery", "capacity", "3");
    put(root, "hidpp/scope", "Device");
    r = battery_guard_read(root);
    assert(r.percent == 42);               // a mouse battery is ignored
    supply(root, "AC", "Mains", "online", "1");
    r = battery_guard_read(root);
    assert(!r.discharging);                // mains online

    battery_guard_default_config(&config);
    struct battery_guard_state state = {0};
    struct battery_reading discharging = {.present = true, .percent = 50, .discharging = true};
    assert(battery_guard_step(&state, &config, discharging, 0) == BATTERY_EVENT_NONE);
    discharging.percent = 10;
    assert(battery_guard_step(&state, &config, discharging, 10) == BATTERY_EVENT_LOW);
    assert(battery_guard_step(&state, &config, discharging, 40) == BATTERY_EVENT_NONE);
    discharging.percent = 5;
    assert(battery_guard_step(&state, &config, discharging, 100) == BATTERY_EVENT_CRITICAL);
    assert(battery_guard_step(&state, &config, discharging, 110) == BATTERY_EVENT_NONE);
    assert(battery_guard_step(&state, &config, discharging, 130) == BATTERY_EVENT_ACT);
    assert(battery_guard_step(&state, &config, discharging, 140) == BATTERY_EVENT_NONE);
    // Plugging in cancels the countdown and re-arms the warnings.
    discharging.discharging = false;
    assert(battery_guard_step(&state, &config, discharging, 150) == BATTERY_EVENT_NONE);
    discharging.discharging = true;
    assert(battery_guard_step(&state, &config, discharging, 200) == BATTERY_EVENT_CRITICAL);
    // Plugged in during the grace period: no action.
    discharging.discharging = false;
    assert(battery_guard_step(&state, &config, discharging, 210) == BATTERY_EVENT_NONE);
    assert(battery_guard_step(&state, &config, discharging, 260) == BATTERY_EVENT_NONE);
    printf("battery guard ok\n");
    return 0;
}
