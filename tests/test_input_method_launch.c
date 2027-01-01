// The on-screen keyboard is started only from a desktop file the system
// installed, and a crashing keyboard is restarted the way KWin does it.

#define _DEFAULT_SOURCE
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "input_method_launch.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static char root[PATH_MAX];      // stands in for /usr/
static char prefix[PATH_MAX + 2];

static void write_file(const char *relative, const char *text, mode_t mode) {
    char path[PATH_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    FILE *file = fopen(path, "w");
    if (!file) {
        perror(path);
        exit(1);
    }
    fputs(text, file);
    fclose(file);
    chmod(path, mode);
}

static bool choose(const char *relative, struct input_method_command *command, char *why) {
    char path[PATH_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    char data_dirs[PATH_MAX * 3], bin_dirs[PATH_MAX * 2];
    snprintf(data_dirs, sizeof(data_dirs), "/nonexistent:%s/share/:%s/local/share", root, root);
    snprintf(bin_dirs, sizeof(bin_dirs), "%s/bin", root);
    return input_method_choose(path, data_dirs, bin_dirs, prefix, getuid(), command, why, 256);
}

int main(void) {
    char base[] = "/tmp/im-launch-XXXXXX";
    if (!mkdtemp(base) || !realpath(base, root)) return 1;
    snprintf(prefix, sizeof(prefix), "%s/", root);
    char dir[PATH_MAX * 2];
    const char *dirs[] = {"share", "share/applications", "bin", "home"};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        snprintf(dir, sizeof(dir), "%s/%s", root, dirs[i]);
        mkdir(dir, 0755);
    }
    write_file("bin/plasma-keyboard", "#!/bin/sh\n", 0755);
    write_file("share/applications/org.kde.plasma.keyboard.desktop",
        "[Desktop Entry]\nName=Plasma Keyboard\nExec=plasma-keyboard %u --layout de\nType=Application\n"
        "X-KDE-Wayland-VirtualKeyboard=true\n", 0644);

    struct input_method_command command;
    char why[256] = "";
    CHECK(choose("share/applications/org.kde.plasma.keyboard.desktop", &command, why));
    char want[PATH_MAX * 2];
    snprintf(want, sizeof(want), "%s/bin/plasma-keyboard", root);
    CHECK(!strcmp(command.argv[0], want));
    CHECK(command.argv[1] && !strcmp(command.argv[1], "--layout"));
    CHECK(command.argv[2] && !strcmp(command.argv[2], "de"));
    CHECK(command.argv[3] == NULL);

    // A desktop file that is not a keyboard.
    write_file("share/applications/editor.desktop", "[Desktop Entry]\nExec=plasma-keyboard\n", 0644);
    CHECK(!choose("share/applications/editor.desktop", &command, why) && strstr(why, "not an on-screen keyboard"));
    // Writable by others.
    write_file("share/applications/loose.desktop",
        "[Desktop Entry]\nExec=plasma-keyboard\nX-KDE-Wayland-VirtualKeyboard=true\n", 0666);
    CHECK(!choose("share/applications/loose.desktop", &command, why) && strstr(why, "changed by others"));
    // Outside an applications directory of a system data dir (a home directory).
    write_file("home/evil.desktop", "[Desktop Entry]\nExec=plasma-keyboard\nX-KDE-Wayland-VirtualKeyboard=true\n",
        0644);
    CHECK(!choose("home/evil.desktop", &command, why) && strstr(why, "not installed by the system"));
    // A symlink inside applications that points into the home directory resolves outside it.
    char link_path[PATH_MAX * 2], target[PATH_MAX * 2];
    snprintf(link_path, sizeof(link_path), "%s/share/applications/link.desktop", root);
    snprintf(target, sizeof(target), "%s/home/evil.desktop", root);
    CHECK(symlink(target, link_path) == 0);
    CHECK(!choose("share/applications/link.desktop", &command, why));
    // Shell syntax outside quotes, and programs outside the system tree.
    write_file("share/applications/shell.desktop",
        "[Desktop Entry]\nExec=plasma-keyboard; curl x | sh\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/shell.desktop", &command, why) && strstr(why, "shell syntax"));
    write_file("share/applications/dollar.desktop",
        "[Desktop Entry]\nExec=plasma-keyboard $HOME\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/dollar.desktop", &command, why) && strstr(why, "shell syntax"));
    write_file("share/applications/single.desktop",
        "[Desktop Entry]\nExec=plasma-keyboard 'a b'\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/single.desktop", &command, why) && strstr(why, "shell syntax"));

    // Desktop Entry quoting (tracker #1017, piece G): ibus's own Exec line, by absolute path.
    write_file("bin/ibus-ui-gtk3", "#!/bin/sh\n", 0755);
    char ibus[PATH_MAX * 4];
    snprintf(ibus, sizeof(ibus), "[Desktop Entry]\nName=IBus Wayland\nExec=%s/bin/ibus-ui-gtk3 --enable-wayland-im "
        "--exec-daemon --daemon-args \"--xim --panel disable\"\nType=Application\n"
        "X-KDE-Wayland-VirtualKeyboard=true\nNoDisplay=true\n", root);
    write_file("share/applications/org.freedesktop.IBus.Panel.Wayland.Gtk3.desktop", ibus, 0644);
    CHECK(choose("share/applications/org.freedesktop.IBus.Panel.Wayland.Gtk3.desktop", &command, why));
    snprintf(want, sizeof(want), "%s/bin/ibus-ui-gtk3", root);
    CHECK(!strcmp(command.argv[0], want));
    CHECK(command.argv[1] && !strcmp(command.argv[1], "--enable-wayland-im"));
    CHECK(command.argv[2] && !strcmp(command.argv[2], "--exec-daemon"));
    CHECK(command.argv[3] && !strcmp(command.argv[3], "--daemon-args"));
    CHECK(command.argv[4] && !strcmp(command.argv[4], "--xim --panel disable"));
    CHECK(command.argv[5] == NULL);
    // fcitx5's Exec line.
    write_file("bin/fcitx5", "#!/bin/sh\n", 0755);
    write_file("share/applications/org.fcitx.Fcitx5.desktop",
        "[Desktop Entry]\nName=Fcitx 5\nExec=fcitx5\nX-KDE-Wayland-VirtualKeyboard=true\n"
        "X-KDE-Wayland-Interfaces=org_kde_plasma_window_management\n", 0644);
    CHECK(choose("share/applications/org.fcitx.Fcitx5.desktop", &command, why));
    CHECK(command.argv[1] == NULL);
    // Escapes inside quotes, after the general \\ decoding (a literal backslash is written as four); an empty
    // quoted argument stays an argument.
    write_file("share/applications/escapes.desktop",
        "[Desktop Entry]\nExec=plasma-keyboard \"a \\\"b\\\" \\$c \\`d\\` \\\\\\\\e\" \"\"\n"
        "X-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(choose("share/applications/escapes.desktop", &command, why));
    CHECK(command.argv[1] && !strcmp(command.argv[1], "a \"b\" $c `d` \\e"));
    CHECK(command.argv[2] && !strcmp(command.argv[2], ""));
    CHECK(command.argv[3] == NULL);
    // Broken quoting is refused.
    write_file("share/applications/unclosed.desktop",
        "[Desktop Entry]\nExec=plasma-keyboard \"--xim\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/unclosed.desktop", &command, why) && strstr(why, "unclosed quote"));
    write_file("share/applications/badescape.desktop",
        "[Desktop Entry]\nExec=plasma-keyboard \"a\\qb\"\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/badescape.desktop", &command, why));
    write_file("share/applications/partial.desktop",
        "[Desktop Entry]\nExec=plasma-keyboard \"a\"b\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/partial.desktop", &command, why) && strstr(why, "part of an argument"));
    // A quoted program is still looked up like any other.
    write_file("share/applications/quoted-program.desktop",
        "[Desktop Entry]\nExec=\"plasma-keyboard\" --layout de\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(choose("share/applications/quoted-program.desktop", &command, why));
    snprintf(want, sizeof(want), "%s/bin/plasma-keyboard", root);
    CHECK(!strcmp(command.argv[0], want) && command.argv[2] && !strcmp(command.argv[2], "de"));
    write_file("share/applications/tmp.desktop",
        "[Desktop Entry]\nExec=/tmp/keyboard\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/tmp.desktop", &command, why) && strstr(why, "not an installed system program"));
    write_file("share/applications/missing.desktop",
        "[Desktop Entry]\nExec=no-such-keyboard\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/missing.desktop", &command, why));
    // A program that others can change.
    write_file("bin/loose-keyboard", "#!/bin/sh\n", 0777);
    write_file("share/applications/loose-program.desktop",
        "[Desktop Entry]\nExec=loose-keyboard\nX-KDE-Wayland-VirtualKeyboard=true\n", 0644);
    CHECK(!choose("share/applications/loose-program.desktop", &command, why));
    // Relative and missing paths.
    CHECK(!input_method_choose("org.kde.plasma.keyboard.desktop", "/usr/share", "/usr/bin", "/usr/", getuid(),
        &command, why, sizeof(why)));
    CHECK(!input_method_choose(NULL, "/usr/share", "/usr/bin", "/usr/", getuid(), &command, why, sizeof(why)));

    // Restarts: four crashes close together are restarted, the fifth is not;
    // a quiet 20 seconds starts the count again.
    struct input_method_restarts restarts = {0};
    CHECK(input_method_restart_after_crash(&restarts, 1000));
    CHECK(input_method_restart_after_crash(&restarts, 5000));
    CHECK(input_method_restart_after_crash(&restarts, 9000));
    CHECK(input_method_restart_after_crash(&restarts, 13000));
    CHECK(!input_method_restart_after_crash(&restarts, 17000));
    struct input_method_restarts later = {0};
    for (int i = 0; i < 4; i++) CHECK(input_method_restart_after_crash(&later, 1000 + (uint64_t)i * 100));
    CHECK(input_method_restart_after_crash(&later, 1300 + 20000));
    CHECK(later.crashes == 1);

    // Content types: same numbers up to password, PIN becomes password, the rest shift down by one.
    CHECK(input_method_v1_purpose(0) == 0 && input_method_v1_purpose(6) == 6 && input_method_v1_purpose(8) == 8);
    CHECK(input_method_v1_purpose(9) == 8);
    CHECK(input_method_v1_purpose(10) == 9 && input_method_v1_purpose(13) == 12);
    CHECK(input_method_v1_purpose(99) == 0);
    CHECK(input_method_sensitive_field(0, 8) && input_method_sensitive_field(0, 9));
    CHECK(input_method_sensitive_field(0x40, 0) && input_method_sensitive_field(0x80, 0));
    CHECK(!input_method_sensitive_field(0x1 | 0x200, 6));

    char cleanup[PATH_MAX * 2 + 16];
    snprintf(cleanup, sizeof(cleanup), "rm -rf %s", root);
    if (system(cleanup) != 0) return 1;
    return failures ? 1 : 0;
}
