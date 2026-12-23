// One value read from and written into KConfig text, keeping every other line.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "kconfig_file.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static bool same(char *got, const char *want) {
    const bool equal = got && strcmp(got, want) == 0;
    if (!equal) fprintf(stderr, "got:\n%s\nwant:\n%s\n", got ? got : "(null)", want);
    free(got);
    return equal;
}

int main(void) {
    const char *kwinrc =
        "[NightColor]\nActive=true\n\n[Input]\n TabletMode = on \nOther=1\n\n[Wayland]\nInputMethod[$e]=/usr/share/applications/org.kde.plasma.keyboard.desktop\n[A][B]\nKey=nested\n";
    char value[128];
    CHECK(kconfig_text_value(kwinrc, "Input", "TabletMode", value, sizeof(value)) && !strcmp(value, "on"));
    CHECK(kconfig_text_value(kwinrc, "Wayland", "InputMethod", value, sizeof(value))
        && !strcmp(value, "/usr/share/applications/org.kde.plasma.keyboard.desktop"));
    CHECK(kconfig_text_value(kwinrc, "A][B", "Key", value, sizeof(value)) && !strcmp(value, "nested"));
    CHECK(!kconfig_text_value(kwinrc, "Input", "Missing", value, sizeof(value)));
    CHECK(!kconfig_text_value(kwinrc, "NightColor", "TabletMode", value, sizeof(value)));
    CHECK(!kconfig_text_value(kwinrc, "Input", "TabletMode", value, 2)); // does not fit
    CHECK(!kconfig_text_value(NULL, "Input", "TabletMode", value, sizeof(value)));
    // A key with a prefix of another key's name is not that key.
    CHECK(!kconfig_text_value("[Input]\nTabletModeX=on\n", "Input", "TabletMode", value, sizeof(value)));

    // Replace in place.
    CHECK(same(kconfig_text_with_value("[Input]\nTabletMode=on\nOther=1\n", "Input", "TabletMode", "off"),
        "[Input]\nTabletMode=off\nOther=1\n"));
    // Add to an existing group, before the next group and its blank line.
    CHECK(same(kconfig_text_with_value("[Input]\nOther=1\n\n[Wayland]\nX=1\n", "Input", "TabletMode", "auto"),
        "[Input]\nOther=1\nTabletMode=auto\n\n[Wayland]\nX=1\n"));
    // Add to a group that is last and has no trailing newline.
    CHECK(same(kconfig_text_with_value("[Input]\nOther=1", "Input", "TabletMode", "on"),
        "[Input]\nOther=1\nTabletMode=on\n"));
    // Add a missing group at the end.
    CHECK(same(kconfig_text_with_value("[NightColor]\nActive=true\n", "Input", "TabletMode", "on"),
        "[NightColor]\nActive=true\n\n[Input]\nTabletMode=on\n"));
    CHECK(same(kconfig_text_with_value(NULL, "Input", "TabletMode", "on"), "[Input]\nTabletMode=on\n"));
    CHECK(same(kconfig_text_with_value("", "Input", "TabletMode", "on"), "[Input]\nTabletMode=on\n"));
    // An empty group header.
    CHECK(same(kconfig_text_with_value("[Input]\n[Wayland]\nX=1\n", "Input", "TabletMode", "on"),
        "[Input]\nTabletMode=on\n[Wayland]\nX=1\n"));

    // Files: XDG_CONFIG_HOME decides the path; a new file is private; other lines survive.
    char dir[] = "/tmp/kconfig-test-XXXXXX";
    if (!mkdtemp(dir)) return 1;
    setenv("XDG_CONFIG_HOME", dir, 1);
    char path[512];
    CHECK(kconfig_config_path("kwinrc", path, sizeof(path)));
    char want[512];
    snprintf(want, sizeof(want), "%s/kwinrc", dir);
    CHECK(!strcmp(path, want));
    CHECK(!kconfig_file_value(path, "Input", "TabletMode", value, sizeof(value)));
    CHECK(kconfig_file_set_value(path, "Input", "TabletMode", "on"));
    struct stat info;
    CHECK(stat(path, &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(kconfig_file_value(path, "Input", "TabletMode", value, sizeof(value)) && !strcmp(value, "on"));
    CHECK(kconfig_file_set_value(path, "NightColor", "Active", "true"));
    CHECK(kconfig_file_set_value(path, "Input", "TabletMode", "off"));
    CHECK(kconfig_file_value(path, "Input", "TabletMode", value, sizeof(value)) && !strcmp(value, "off"));
    CHECK(kconfig_file_value(path, "NightColor", "Active", value, sizeof(value)) && !strcmp(value, "true"));
    // A value with a newline would add a line of its own: refused.
    CHECK(!kconfig_file_set_value(path, "Input", "TabletMode", "on\n[Wayland]"));
    unlink(path);
    rmdir(dir);
    return failures ? 1 : 0;
}
