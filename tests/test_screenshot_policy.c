// Who may take a screenshot, and how the picture is laid out (screenshot_policy.c).

#define _DEFAULT_SOURCE
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "screenshot_policy.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

#define REQUIRE(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: required check failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1); \
        } \
    } while (0)

static void write_file(const char *path, const char *text, mode_t mode) {
    FILE *f = fopen(path, "w");
    REQUIRE(f);
    fputs(text, f);
    fclose(f);
    REQUIRE(chmod(path, mode) == 0);
}

static void test_desktop_parsing(void) {
    char program[256];
    CHECK(screenshot_policy_desktop_grants(
        "[Desktop Entry]\nName=Spectacle\nExec=/usr/bin/spectacle -f\n"
        "X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n", "org.kde.KWin.ScreenShot2",
        program, sizeof(program)));
    CHECK(strcmp(program, "/usr/bin/spectacle") == 0);

    // Lists with either separator, and spaces around items.
    CHECK(screenshot_policy_desktop_grants(
        "[Desktop Entry]\nExec=tool\nX-KDE-DBUS-Restricted-Interfaces=org.kde.kwin.Screenshot, org.kde.KWin.ScreenShot2 ;\n",
        "org.kde.KWin.ScreenShot2", program, sizeof(program)));
    CHECK(strcmp(program, "tool") == 0);

    // Quoted program with a space.
    CHECK(screenshot_policy_desktop_grants(
        "[Desktop Entry]\nExec=\"/opt/my tool/bin\" %u\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n",
        "org.kde.KWin.ScreenShot2", program, sizeof(program)));
    CHECK(strcmp(program, "/opt/my tool/bin") == 0);

    // A different interface, a prefix of the right one, the key in another group, no Exec: no grant.
    CHECK(!screenshot_policy_desktop_grants(
        "[Desktop Entry]\nExec=tool\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot\n",
        "org.kde.KWin.ScreenShot2", program, sizeof(program)));
    CHECK(!screenshot_policy_desktop_grants(
        "[Desktop Entry]\nExec=tool\n[Desktop Action x]\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n",
        "org.kde.KWin.ScreenShot2", program, sizeof(program)));
    CHECK(!screenshot_policy_desktop_grants(
        "[Desktop Entry]\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n",
        "org.kde.KWin.ScreenShot2", program, sizeof(program)));
    CHECK(!screenshot_policy_desktop_grants(
        "[Desktop Entry]\n#X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\nExec=tool\n",
        "org.kde.KWin.ScreenShot2", program, sizeof(program)));
    // The first Exec wins; an action's Exec does not replace it.
    CHECK(screenshot_policy_desktop_grants(
        "[Desktop Entry]\nExec=first\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n"
        "[Desktop Action a]\nExec=second\n", "org.kde.KWin.ScreenShot2", program, sizeof(program)));
    CHECK(strcmp(program, "first") == 0);
}

static void test_allows(void) {
    char root[] = "/tmp/screenshot-policy-XXXXXX";
    REQUIRE(mkdtemp(root));
    REQUIRE(chmod(root, 0755) == 0);
    char apps[PATH_MAX], bin[PATH_MAX], tool[PATH_MAX + 64], other[PATH_MAX + 64], desktop[PATH_MAX + 64];
    snprintf(apps, sizeof(apps), "%s/applications", root);
    snprintf(bin, sizeof(bin), "%s/bin", root);
    snprintf(tool, sizeof(tool), "%s/tool", bin);
    snprintf(other, sizeof(other), "%s/other", bin);
    snprintf(desktop, sizeof(desktop), "%s/org.example.tool.desktop", apps);
    REQUIRE(mkdir(apps, 0755) == 0 && mkdir(bin, 0755) == 0);
    write_file(tool, "#!/bin/sh\n", 0755);
    write_file(other, "#!/bin/sh\n", 0755);
    write_file(desktop, "[Desktop Entry]\nExec=tool --flag\n"
        "X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n", 0644);

    const char *app_dirs[] = {"/nonexistent/applications", apps};
    const char *program_dirs[] = {bin};
    const struct screenshot_policy_config config = {
        .application_dirs = app_dirs, .application_dir_count = 2,
        .program_dirs = program_dirs, .program_dir_count = 1,
        .trusted_owner = getuid(),
    };
    char real_tool[PATH_MAX], real_other[PATH_MAX], why[160];
    REQUIRE(realpath(tool, real_tool) && realpath(other, real_other));

    CHECK(screenshot_policy_allows(&config, real_tool, "org.kde.KWin.ScreenShot2", why, sizeof(why)));
    CHECK(!screenshot_policy_allows(&config, real_tool, "org.kde.KWin.ScreenShot3", why, sizeof(why)));
    CHECK(!screenshot_policy_allows(&config, real_other, "org.kde.KWin.ScreenShot2", why, sizeof(why)));
    CHECK(strstr(why, "desktop file") != NULL);

    // Another owner is never trusted.
    struct screenshot_policy_config foreign = config;
    foreign.trusted_owner = getuid() + 1;
    CHECK(!screenshot_policy_allows(&foreign, real_tool, "org.kde.KWin.ScreenShot2", why, sizeof(why)));

    // A program file others can write is refused, whatever the desktop files say.
    REQUIRE(chmod(tool, 0775) == 0);
    CHECK(!screenshot_policy_allows(&config, real_tool, "org.kde.KWin.ScreenShot2", why, sizeof(why)));
    CHECK(strstr(why, "can be changed") != NULL);
    REQUIRE(chmod(tool, 0755) == 0);

    // So is a program in a folder others can write.
    REQUIRE(chmod(bin, 0777) == 0);
    CHECK(!screenshot_policy_allows(&config, real_tool, "org.kde.KWin.ScreenShot2", why, sizeof(why)));
    REQUIRE(chmod(bin, 0755) == 0);

    // A desktop file others can write does not count, nor one in a folder others can write.
    REQUIRE(chmod(desktop, 0666) == 0);
    CHECK(!screenshot_policy_allows(&config, real_tool, "org.kde.KWin.ScreenShot2", why, sizeof(why)));
    REQUIRE(chmod(desktop, 0644) == 0);
    REQUIRE(chmod(apps, 0777) == 0);
    CHECK(!screenshot_policy_allows(&config, real_tool, "org.kde.KWin.ScreenShot2", why, sizeof(why)));
    REQUIRE(chmod(apps, 0755) == 0);

    // A symbolic link named like a desktop file is not followed.
    char link_path[PATH_MAX + 64];
    snprintf(link_path, sizeof(link_path), "%s/link.desktop", apps);
    REQUIRE(unlink(desktop) == 0);
    char elsewhere[PATH_MAX + 64];
    snprintf(elsewhere, sizeof(elsewhere), "%s/elsewhere.desktop", root);
    write_file(elsewhere, "[Desktop Entry]\nExec=tool\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n",
        0644);
    REQUIRE(symlink(elsewhere, link_path) == 0);
    CHECK(!screenshot_policy_allows(&config, real_tool, "org.kde.KWin.ScreenShot2", why, sizeof(why)));

    // An absolute Exec path works too.
    char absolute[PATH_MAX + 256];
    snprintf(absolute, sizeof(absolute), "[Desktop Entry]\nExec=%s\n"
        "X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n", tool);
    write_file(desktop, absolute, 0644);
    CHECK(screenshot_policy_allows(&config, real_tool, "org.kde.KWin.ScreenShot2", why, sizeof(why)));

    // Relative paths and unknown programs are refused.
    CHECK(!screenshot_policy_allows(&config, "tool", "org.kde.KWin.ScreenShot2", why, sizeof(why)));
    CHECK(!screenshot_policy_allows(&config, NULL, "org.kde.KWin.ScreenShot2", why, sizeof(why)));

    unlink(link_path);
    unlink(elsewhere);
    unlink(desktop);
    unlink(tool);
    unlink(other);
    rmdir(apps);
    rmdir(bin);
    rmdir(root);
}

static void test_geometry(void) {
    // A 1.5x laptop panel left of a 1x monitor, the monitor 120 px lower.
    const struct shot_screen screens[] = {
        {.name = "eDP-1", .box = {0, 0, 1280, 800}, .scale = 1.5},
        {.name = "DP-2", .box = {1280, 120, 1920, 1080}, .scale = 1.0},
    };
    struct shot_plan plan;

    CHECK(shot_plan_workspace(screens, 2, false, &plan));
    CHECK(plan.area.x == 0 && plan.area.y == 0 && plan.area.width == 3200 && plan.area.height == 1200);
    CHECK(plan.scale == 1.0 && plan.width == 3200 && plan.height == 1200 && plan.source_count == 2);
    CHECK(plan.sources[1].screen == 1 && plan.sources[1].x == 1280 && plan.sources[1].y == 120);

    CHECK(shot_plan_workspace(screens, 2, true, &plan));
    CHECK(plan.scale == 1.5 && plan.width == 4800 && plan.height == 1800);

    CHECK(shot_plan_screen(screens, 2, 0, true, &plan));
    CHECK(plan.width == 1920 && plan.height == 1200 && plan.source_count == 1 && plan.sources[0].screen == 0);
    CHECK(shot_plan_screen(screens, 2, 1, false, &plan));
    CHECK(plan.area.x == 1280 && plan.area.y == 120 && plan.width == 1920 && plan.height == 1080);
    CHECK(plan.sources[0].x == 0 && plan.sources[0].y == 0);
    CHECK(!shot_plan_screen(screens, 2, 2, false, &plan));

    // An area across both screens places each relative to the area.
    CHECK(shot_plan_area(screens, 2, (struct shot_rect){1200, 100, 200, 100}, false, &plan));
    CHECK(plan.source_count == 2 && plan.width == 200 && plan.height == 100);
    CHECK(plan.sources[0].x == -1200 && plan.sources[0].y == -100);
    CHECK(plan.sources[1].x == 80 && plan.sources[1].y == 20);
    // An area on the monitor only takes the monitor's scale.
    CHECK(shot_plan_area(screens, 2, (struct shot_rect){2000, 500, 100, 100}, true, &plan));
    CHECK(plan.source_count == 1 && plan.scale == 1.0);
    // Empty, off every screen, or too large: refused.
    CHECK(!shot_plan_area(screens, 2, (struct shot_rect){0, 0, 0, 10}, false, &plan));
    CHECK(!shot_plan_area(screens, 2, (struct shot_rect){-500, -500, 100, 100}, false, &plan));
    CHECK(!shot_plan_area(screens, 2, (struct shot_rect){0, 0, 20000, 100}, false, &plan));
    const struct shot_screen huge[] = {{.name = "X", .box = {0, 0, 16000, 16000}, .scale = 1.0}};
    CHECK(!shot_plan_workspace(huge, 1, false, &plan)); // 1 GB of pixels

    CHECK(shot_plan_window(640, 480, 2.0, true, &plan));
    CHECK(plan.width == 1280 && plan.height == 960 && plan.sources[0].screen == SHOT_WINDOW);
    CHECK(shot_plan_window(640, 480, 2.0, false, &plan) && plan.width == 640);
    CHECK(shot_plan_window(640, 480, 0.0, true, &plan) && plan.scale == 1.0);
    CHECK(!shot_plan_window(0, 480, 1.0, false, &plan));

    CHECK(shot_find_screen(screens, 2, "DP-2") == 1);
    CHECK(shot_find_screen(screens, 2, "HDMI-A-1") == SIZE_MAX);
    CHECK(shot_find_screen(screens, 2, NULL) == SIZE_MAX);
}

static void test_status(void) {
    struct shot_plan plan;
    REQUIRE(shot_plan_window(100, 50, 1.0, false, &plan));
    uint32_t stride = 0, format = 0;
    CHECK(shot_parse_status("ok 100 50 400 6\n", &plan, &stride, &format));
    CHECK(stride == 400 && format == SHOT_QIMAGE_ARGB32_PREMULTIPLIED);
    CHECK(!shot_parse_status("ok 100 50 400 6", &plan, &stride, &format));      // no newline
    CHECK(!shot_parse_status("ok 100 51 400 6\n", &plan, &stride, &format));    // not the planned size
    CHECK(!shot_parse_status("ok 100 50 404 6\n", &plan, &stride, &format));    // padded rows
    CHECK(!shot_parse_status("ok 100 50 400 5\n", &plan, &stride, &format));    // another format
    CHECK(!shot_parse_status("ok -100 50 400 6\n", &plan, &stride, &format));
    CHECK(!shot_parse_status("ok 100 50 400 6 \n", &plan, &stride, &format));
    CHECK(!shot_parse_status("fail\n", &plan, &stride, &format));
    CHECK(!shot_parse_status(NULL, &plan, &stride, &format));
}

int main(void) {
    test_desktop_parsing();
    test_allows();
    test_geometry();
    test_status();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("screenshot policy: all checks passed");
    return 0;
}
