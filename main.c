#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <wlr/backend.h>
#include <wlr/backend/drm.h>
#include <wlr/backend/headless.h>
#include <wlr/backend/wayland.h>
#ifdef MYTOP_HAVE_LIBINPUT
#include <libinput.h>
#include <wlr/backend/libinput.h>
#endif
#include <wlr/config.h>
#include <wlr/interfaces/wlr_keyboard.h>
#if WLR_HAS_XWAYLAND
#include <wlr/xwayland/server.h>
#include <wlr/xwayland/shell.h>
#include <wlr/xwayland/xwayland.h>
#endif
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/pixman.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_tablet_tool.h>
#include <wlr/types/wlr_tablet_v2.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_pointer_gestures_v1.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_switch.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_ext_data_control_v1.h>
#include <wlr/types/wlr_text_input_v3.h>
#include <wlr/types/wlr_touch.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_server_decoration.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_foreign_registry.h>
#include <wlr/types/wlr_xdg_foreign_v2.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/box.h>
#include <wlr/util/edges.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>
#include <xkbcommon/xkbcommon.h>

#include "output_config.h"
#include "headless_host.h"
#include "mytop-host-outputs-v1-server-protocol.h"
#include "output_management.h"
#include "output_setups.h"
#include "battery_guard.h"
#include "plasma_shell.h"
#include "activation_feedback.h"
#include "launch_feedback.h"
#include "session_management.h"
#include "session_restore.h"
#include "launch_session.h"
#include "decoration.h"

#ifndef DECORATION_HELPER
#define DECORATION_HELPER "/usr/libexec/rainbow-decoration"
#endif

#ifndef LAUNCH_ICON_HELPER
#define LAUNCH_ICON_HELPER "/usr/libexec/rainbow-launch-icon"
#endif
#include "global_shortcuts.h"
#include "kglobalaccel_host.h"
#include "caller_identity.h"
#include "caller_rules.h"
#include "trusted_prompt.h"
#include "dpms.h"
#include "input_config.h"
#include "kwin_facade.h"
#include "kwin_input_devices.h"
#include "kwin_compositor_dbus.h"
#include "kwin_effects_dbus.h"
#include "kwin_screenshot.h"
#include "kwin_session_dbus.h"
#include "screensaver_host.h"
#include "lock_logind.h"
#include "auto_rotate.h"
#include "form_factor.h"
#include "input_transform.h"
#include "input_method_launch.h"
#include "input_method_v1.h"
#include "input_method_preedit.h"
#include "input_panel.h"
#include "kwin_virtual_keyboard_dbus.h"
#include "touch_edges.h"
#include "touch_swipe.h"
#include "keyboard_avoid.h"
#include "input_panel_place.h"
#include "kconfig_file.h"
#include "tiling.h"
#include "window_options.h"
#include "screen_edges.h"
#include "window_rules.h"
#include "window_menu.h"
#include "kwin_window_info.h"
#include "effects_scene.h"
#include "a11y_effects.h"
#include "a11y_render.h"
#include "blur.h"
#include "nightlight.h"
#include "virtual_keyboard.h"
#include "keyboard_layouts.h"
#include "kde_keyboard_dbus.h"
#include "kde_keystate.h"
#include "keyboard_a11y.h"
#include "mytop-virtual-keyboard-v1-server-protocol.h"
#include "mytop-form-factor-v1-server-protocol.h"
#include "mytop-global-shortcuts-v1-server-protocol.h"
#include "output_order.h"
#include "private_reconnect.h"
#include "session_process.h"
#include "mytop-portal-capture-indicator-v1-server-protocol.h"
#include "window_capture.h"
#include "mytop-shell-lock-v1-server-protocol.h"
#include "direct_logind.h"
#include "sleep_logind.h"
#include "sleep_veil.h"
#include "virtual_desktops.h"
#include "window_desktops.h"
#include "custom_tiles.h"
#include "tile_editor.h"
#include "workspace_server.h"
#include "window_switcher.h"
#include "overview.h"
#include "cursor_theme_runtime.h"
#include "xwayland_listen.h"
// Piece K (K24): every cursor image the compositor sets goes through cursor_theme_runtime.c, so a live theme
// change knows whether to re-show a compositor cursor or leave a client's cursor alone.
#define wlr_cursor_set_xcursor cursor_theme_set_xcursor
#define wlr_cursor_set_surface cursor_theme_set_surface
#include <wlr/types/wlr_buffer.h>

struct window;
struct layer;

struct focus_target {
    struct window *window;
    struct layer *layer;
};

enum scene_layer {
    BACKGROUND, BOTTOM, WINDOWS, TOP, FULLSCREEN, OVERLAY, WINDOW_SWITCHER, DRAG_ICON, CAPTURE_INDICATOR, TRUSTED_PROMPT, LOCK, SCENE_LAYER_COUNT,
};

enum shortcut_key {
    LOCK_KEY = 1 << 0, TERMINAL_KEY = 1 << 1, LAUNCHER_KEY = 1 << 2, EXIT_KEY = 1 << 3,
    SWITCH_KEY = 1 << 4, CLOSE_KEY = 1 << 5,
    MINIMIZE_KEY = 1 << 6, PANEL_KEY = 1 << 7, MAXIMIZE_KEY = 1 << 8,
    FULLSCREEN_KEY = 1 << 9, WORKSPACE_KEY = 1 << 10, CAPTURE_KEY = 1 << 15,
    NEXT_DISPLAY_KEY = 1 << 16, PREVIOUS_DISPLAY_KEY = 1 << 17, ALT_CLOSE_KEY = 1 << 18,
    RUNNER_KEY = 1 << 19, LAVENDER_LOCK_KEY = 1 << 20,
    VOLUME_UP_KEY = 1 << 21, VOLUME_DOWN_KEY = 1 << 22, MUTE_KEY = 1 << 23, MIC_MUTE_KEY = 1 << 24,
    RUNNER_F2_KEY = 1 << 25, CONTROL_KEY = 1 << 26, DOWN_KEY = 1 << 27, SCREENSHOT_KEY = 1 << 28,
    // KWin's Meta+PgUp maximize and Meta+PgDown minimize (one bit, told apart by keycode), Meta+Backspace restore.
    WINDOW_PAGE_KEY = 1 << 29, RESTORE_KEY = 1 << 30,
};

#define WORKSPACE_COUNT 5

static uint32_t shortcut_for_key(uint32_t keycode) {
    if (keycode >= KEY_1 && keycode < KEY_1 + WORKSPACE_COUNT) {
        return WORKSPACE_KEY << (keycode - KEY_1);
    }
    switch (keycode) {
    case KEY_ESC: return LOCK_KEY;
    case KEY_L: return LAVENDER_LOCK_KEY;
    case KEY_ENTER: return TERMINAL_KEY;
    case KEY_D: return LAUNCHER_KEY;
    case KEY_SPACE: return RUNNER_KEY;
    case KEY_F2: return RUNNER_F2_KEY;
    case KEY_VOLUMEUP: return VOLUME_UP_KEY;
    case KEY_VOLUMEDOWN: return VOLUME_DOWN_KEY;
    case KEY_MUTE: return MUTE_KEY;
    case KEY_MICMUTE: return MIC_MUTE_KEY;
    case KEY_E: return EXIT_KEY;
    case KEY_TAB: return SWITCH_KEY;
    case KEY_Q: return CLOSE_KEY;
    case KEY_F4: return ALT_CLOSE_KEY;
    case KEY_M: return MINIMIZE_KEY;
    case KEY_S: return CAPTURE_KEY;
    case KEY_C: return CONTROL_KEY;
    case KEY_P: return PANEL_KEY;
    case KEY_UP: return MAXIMIZE_KEY;
    case KEY_DOWN: return DOWN_KEY;
    case KEY_SYSRQ: return SCREENSHOT_KEY;   // the Print key
    case KEY_RIGHT: return NEXT_DISPLAY_KEY;
    case KEY_LEFT: return PREVIOUS_DISPLAY_KEY;
    case KEY_F: return FULLSCREEN_KEY;
    case KEY_PAGEUP: return WINDOW_PAGE_KEY;
    case KEY_PAGEDOWN: return WINDOW_PAGE_KEY;
    case KEY_BACKSPACE: return RESTORE_KEY;
    default: return 0;
    }
}

struct server;
struct window;

enum { MAX_WINDOW_SHARES = 4, MAX_COMPARTMENT_VIEWS = 4 };

struct compartment_view {
    struct server *server;
    int fd;
    pid_t pid;
    char id[65];
    char uuid[37];
    char execution[65];
    bool serial;
    struct sockaddr_un requester;
    socklen_t requester_size;
    struct wl_event_source *startup_timer;
    struct wl_client *client;
    struct window *window;
    struct wl_listener destroy;
};

struct window_share {
    struct server *server;
    const char *command;
    struct window_capture *capture;
    struct window *window;
    struct wlr_scene_tree *indicator;
    struct wlr_scene_rect *edges[4];
    pid_t pid;
    struct wl_event_source *stop_timer;
    // Remote control of the shared window: a second grant, its own keyboard
    // (so remote modifiers never mix with the local ones), and the buttons
    // the remote side holds down.
    bool control;
    bool remote_keyboard_ready;
    struct wlr_keyboard remote_keyboard;
    double remote_x, remote_y;
    uint32_t remote_buttons[8];
    size_t remote_button_count;
};

struct server {
    float output_scale;
    bool output_scale_explicit;
    const char *touch_output;
    struct wl_display *display;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    struct wlr_scene *scene;
    struct wlr_output_layout *layout;
    struct wlr_scene_output_layout *scene_layout;
    struct wlr_scene_tree *layers[SCENE_LAYER_COUNT];
    struct effects_scene *effects;   // window and desktop animations (piece F)
    struct a11y_render *a11y_render; // zoom, magnifier, invert, colour correction, visual bell
    struct blur_manager *blur;        // KDE blur and background contrast behind panels and popups
    struct a11y_settings a11y_settings;
    struct a11y_state a11y;
    uint32_t a11y_swallowed[8];
    size_t a11y_swallowed_count;
    // Overview, Present Windows and Grid View (piece C): buttons pressed while it was open, whose releases
    // stay with it, and the four-finger touchpad swipe that opens it.
    struct overview *overview;
    uint32_t overview_buttons;
    bool overview_swipe;
    double overview_swipe_dy;
    struct wlr_cursor *cursor;
    struct wlr_relative_pointer_manager_v1 *relative_pointer;
    struct wlr_pointer_constraints_v1 *pointer_constraints;
    struct wlr_pointer_gestures_v1 *pointer_gestures;
    struct wl_listener swipe_begin, swipe_update, swipe_end, pinch_begin, pinch_update, pinch_end,
        hold_begin, hold_end;
    // A three-finger swipe is the compositor's: it switches workspaces and never reaches a client.
    bool swipe_consumed;
    double swipe_travel;
    struct wlr_pointer_constraint_v1 *pointer_constraint;
    struct wl_listener new_pointer_constraint, pointer_constraint_destroy, pointer_constraint_surface_commit;
    struct wl_listener constraint_pointer_focus, constraint_keyboard_focus;
    struct wlr_xcursor_manager *cursor_theme;
    struct cursor_theme_choice cursor_choice;   // theme and size in use (cursor_theme.h)
    void *cursor_theme_watch;                   // KGlobalSettings CursorChanged (piece K)
    struct xwayland_listen *xwayland_listen;     // keys shared with X11 apps, kwinrc [Xwayland] (piece K)
    void *xwayland_settings_watch;
    struct wlr_idle_notifier_v1 *idle_notifier;
    struct wlr_idle_inhibit_manager_v1 *idle_inhibit;
    struct wl_listener new_idle_inhibitor;
    bool idle_inhibited;
    struct wl_event_source *idle_lock_timer;
    int idle_lock_delay_ms;
    int keyboard_repeat_rate, keyboard_repeat_delay;
    struct input_config input_config;
    struct dpms *dpms;
    struct wlr_seat *seat;
    struct wl_list devices;
    struct wl_list touch_contacts;
    uint32_t next_touch_id;
    struct wl_list mapped_windows;
    struct device *switcher_device;
    struct wlr_scene_buffer *switcher_surface;
    struct window *switcher_windows[SWITCHER_MAX_WINDOWS];
    size_t switcher_count, switcher_selected, switcher_touch_first, switcher_touch_rows;
    struct wlr_box switcher_touch_box;
    struct wlr_output *switcher_touch_output;
    unsigned switcher_epoch;
    // KDE's Alt+Tab (tracker #1017 piece C): the Thumbnail Grid view, kwinrc [TabBox] as read when it opened,
    // the modifier whose release picks the window, the popup delay and the Highlight Windows state.
    struct switcher_view *switcher_view;
    struct switcher_config switcher_config;
    uint32_t switcher_modifier;
    bool switcher_shown;
    struct wl_event_source *switcher_delay;
    struct window *switcher_lit;
    bool switcher_lit_forced;
    struct window *switcher_hidden[SWITCHER_MAX_HIDDEN];
    size_t switcher_hidden_count;
    struct window *front_fullscreen;
    struct window *grabbed_window;
    double move_offset_x, move_offset_y;
    uint32_t resize_edges;
    struct wlr_box resize_origin;
    int resize_width, resize_height;
    unsigned workspace;
    struct wl_list outputs;
    struct output_order *output_order;
    struct output_management *output_management;
    struct setup_store *setups;
    struct wl_event_source *setups_idle;
    bool setups_idle_remember, setups_idle_reconcile, setups_skip_remember;
    // A reconcile wanted while locked runs at unlock; an output set whose saved layout was refused is not tried again
    // until the set changes (tracker #1040, item 03).
    bool setups_reconcile_pending;
    char setups_failed[SETUPS_MAX_OUTPUTS * (SETUPS_ID_LEN + 1) + 8];
    struct global_shortcuts *global_shortcuts;
    struct plasma_shell *plasma_shell;
    struct activation_feedback *activation_feedback;
    struct session_management *session_management;  // session restore (tracker #1017, K22)
    struct launch_session *launch;
    // Server-side decorations (decoration.h, tracker #1017 K21): the helper, both decoration protocols,
    // and the window whose frame the pointer is on or pressed.
    struct decoration_manager *decorations;
    struct wlr_server_decoration_manager *kde_decorations;
    struct wl_list xdg_decorations;  // window_decoration
    struct wl_listener new_kde_decoration;
    struct window *decoration_pointer_window, *decoration_press_window;
    uint32_t decoration_buttons;
    struct kglobalaccel_host *kglobalaccel;
    // What the person has allowed programs to do over the bus (see caller_rules.h); lives as long as the session.
    struct caller_rules *caller_rules;
    // The trusted prompt (trusted_prompt.h): its questions, and what it puts on screen while one is up.
    struct trusted_prompt *prompt;
    struct wlr_scene_rect *prompt_dim;
    struct wlr_scene_buffer *prompt_surface;
    struct prompt_layout prompt_layout;
    struct wlr_box prompt_box;
    struct wl_event_source *prompt_timer;
    // The interactive screenshot pick (screenshot_pick.h, tracker #1040 item 01) and what it puts on screen. Like the
    // prompt it takes the seat's own pointer, touch and keys while up; no client sees them.
    struct shot_pick shot_pick;
    kwin_screenshot_pick_done_fn shot_pick_done;
    void *shot_pick_token;
    struct wlr_scene_rect *shot_pick_highlight;
    struct wlr_scene_buffer *shot_pick_banner;
    struct wl_event_source *shot_pick_timer;
    char caller_rules_path[4096]; // where "Allow always" answers are kept between sessions; empty when unknown
    char global_shortcuts_path[4096]; // where global shortcut keys are kept between sessions (tracker #1040, item 04)
    struct kwin_facade *kwin_facade;
    struct kwin_input_devices *input_devices;
    // KWin's /Effects, /Compositor and /Session objects and its screenshot service (tracker #1017, piece H).
    struct kwin_effects_dbus *kwin_effects;
    struct kwin_compositor_dbus *kwin_compositor;
    struct kwin_session_dbus *kwin_session;
    struct kwin_screenshot *kwin_screenshot;
    struct screensaver_host *screensaver;
    struct keyboard_layouts *keyboard_layouts; // kxkbrc layouts, one keymap and layout for every keyboard (#1017 K2)
    struct kde_keyboard_dbus *kde_keyboard;     // org.kde.keyboard and System Settings' save notices
    bool syncing_keyboards;
    struct kde_keystate *keystate;              // org_kde_kwin_keystate for the keyboard indicator
    struct keyboard_a11y *keyboard_a11y;        // sticky and bounce keys from kaccessrc (#1017 K19)
    struct lock_logind *lock_logind;
    bool screensaver_inhibited;
    uint64_t last_activity_ms;
    struct form_factor *form_factor;
    struct auto_rotate *auto_rotate;
    struct wlr_scene_rect *snap_preview;
    // Quick tiling (tiling.h): kwinrc [Windows] settings, and the drag zone under the pointer with the time it
    // appeared, for KWin's wait at an edge that borders another display.
    struct tiling_config tiling;
    struct tiling_drag_zone snap_zone;
    uint64_t snap_zone_since_ms;
    struct wl_event_source *snap_delay_timer;
    // Custom tile layouts (tracker #1017, piece E6), one per desktop and display, read from kwinrc [Tiling] when
    // first needed and written back two seconds after a change, as KWin's TileManager does.
    struct tile_layout *tile_layouts;
    size_t tile_layout_count;
    struct wl_event_source *tile_save_timer;
    int custom_snap_tile;             // the custom tile a Shift-drag would drop the window into, or -1
    struct output *custom_snap_output;
    // The tile editor (Meta+T, tile_editor.h): one view per display, as KWin's effect shows it on every screen.
    bool tile_editor_open;
    struct tile_editor_display {
        struct output *output;
        struct wlr_scene_buffer *surface;
        bool layouts_open;
        struct tile_editor_hit hover;
    } tile_editor_displays[16];
    size_t tile_editor_display_count;
    struct tile_editor_hit tile_editor_drag;  // a handle or floating tile being dragged (TILE_EDITOR_NONE: none)
    struct output *tile_editor_drag_output;
    double tile_editor_drag_x, tile_editor_drag_y;
    uint32_t tile_editor_button, tile_editor_key; // a press the editor took, whose release it takes too
    // Window behaviour from kwinrc (window_options.h). `policy_button` is a press the compositor kept for a
    // Meta+button command, so its release is kept too. Focus follows the pointer through `focus_timer`, after
    // KWin's DelayFocusInterval; `focus_without_raise` lets that focus leave the stacking as it is.
    struct window_options window_options;
    uint32_t policy_button;
    struct window *focus_pending, *raise_pending;
    struct wl_event_source *focus_timer, *raise_timer;
    bool focus_without_raise;
    // Pointer screen edges and hot corners from kwinrc (screen_edges.h).
    struct screen_edges screen_edges;
    // Window rules from kwinrulesrc (window_rules.h), read with the other window settings.
    struct window_rules window_rules;
    // The window menu (window_menu.h): its panels on screen, the window it is for, and a key or button press the
    // menu took, so its release is kept too. `menu_grab` is a Move or Resize chosen in the menu, ended by a click.
    struct window_menu window_menu;
    bool window_menu_open, menu_grab;
    struct window *window_menu_window;
    struct wlr_scene_buffer *window_menu_surfaces[WINDOW_MENU_PANEL_COUNT];
    uint32_t window_menu_key, window_menu_button;
    // org.kde.KWin getWindowInfo/queryWindowInfo for the Window Rules page (kwin_window_info.h); `picking_window`
    // while the person picks a window for it.
    struct kwin_window_info *kwin_window_info;
    bool picking_window;
    bool showing_desktop;
    struct nightlight_config nightlight_config;
    struct nightlight_schedule nightlight_schedule;
    struct wl_event_source *nightlight_timer;
    struct wl_event_source *battery_timer;
    struct battery_guard_state battery_state;
    int nightlight_applied_k;       // what the outputs were last given; 0 before the first time
    uint32_t nightlight_preview_k;  // 0 when no preview runs
    int64_t nightlight_preview_end;
    bool nightlight_inhibited;
    bool sensor_valid;
    int sensor_transform;
    // Automatic rotation per output, as KScreen sets it; ~/.config/mytop/auto-rotate.
    struct {
        char name[64];
        uint32_t policy;
    } auto_rotate_policies[8];
    size_t auto_rotate_policy_count;
    struct wl_global *data_control_global, *ext_data_control_global;
    struct virtual_keyboard *virtual_keyboard;
    // The on-screen keyboard (tracker #1018, 3.4): started by Carabiner on a
    // private connection, the only client that sees zwp_input_method_v1.
    struct input_method_v1 *input_method;
    struct wl_client *input_method_client;
    struct wl_listener input_method_client_destroy;
    pid_t input_method_pid;
    struct input_method_restarts input_method_restarts;
    char input_method_desktop[PATH_MAX];      // kwinrc [Wayland] InputMethod when it was last started
    struct text_input *input_method_target;   // the text field the keyboard types into
    uint32_t input_method_serial;
    // fcitx5 and ibus (tracker #1017, piece G): the preedit cursor they asked for, the text to keep if the user
    // leaves the preedit (KWin's m_pendingText), and which keymap the keyboard grab was last sent.
    struct input_method_preedit input_method_preedit;
    char *input_method_pending;
    const struct wlr_keyboard *input_method_grab_keyboard;
    const struct xkb_keymap *input_method_grab_keymap;
    bool last_input_touch;                    // KWin's "non-mouse input": touch or pen came last
    struct input_panel *input_panel;
    struct wlr_scene_tree *input_panel_tree;  // top of the overlay layer, below switcher, prompts and lock
    struct wlr_surface *input_panel_surface;
    struct wlr_scene_tree *input_panel_node;
    bool input_panel_wanted;                  // KWin's show rule said yes for the current text field
    bool input_panel_forced;                  // forceActivate (the tray button) asked for it
    bool input_panel_visible;
    struct kwin_virtual_keyboard_dbus *kwin_virtual_keyboard;   // org.kde.KWin /VirtualKeyboard
    struct touch_edges touch_edges;           // KDE's touchscreen edge swipes (tracker #1018, 3.5)
    struct touch_swipe touch_swipe;           // KDE's three-finger touchscreen swipes (tracker #1018, 3.5)
    struct window *keyboard_window;           // the window the on-screen keyboard moved out of its way
    struct wlr_text_input_manager_v3 *text_input_manager;
    struct wl_list text_inputs;
    struct wl_listener new_text_input, keyboard_focus_change;
    struct wl_list tablet_switches;
    struct wlr_tablet_manager_v2 *tablet_manager;   // zwp_tablet_v2: pens (tracker #1017 K15, #1018)
    struct wl_list pen_tablets;
    struct output_config *output_config;
    struct wl_list layer_surfaces;
    struct wl_list lock_surfaces;
    struct wl_list children;
    const char *display_socket, *locker, *terminal, *launcher, *runner, *wpctl;
    bool launcher_takes_output;
    const char *x11_display;
#if WLR_HAS_XWAYLAND
    bool enable_xwayland, require_xwayland;
    struct wlr_xwayland *xwayland;
    struct wl_listener new_xwayland_surface;
    struct window *xwayland_press_window;
    uint32_t xwayland_press_serial;
#endif
    const char *panel, *panel_config, *panel_style;
    bool panel_requires_config;
    bool panel_recovery_attempted, panel_recovery_pending;
    struct timespec panel_started;
    const char *desktop_session, *session_menu;
    bool private_desktop_session;
    bool exit_shortcut, lavender_lock_shortcut, super_launcher_shortcut;
    bool confirm_session_exit, session_exit_cancelled;
    struct device *super_tap_device;
    uint32_t super_tap_key;
    const char *notifications, *polkit_agent, *activation_environment, *open_home;
    struct window_share shares[MAX_WINDOW_SHARES];
    size_t share_count;
    struct compartment_view compartment_views[MAX_COMPARTMENT_VIEWS];
    size_t compartment_view_count;
    const char *compartment_viewer;
    char compartment_socket_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    int compartment_socket;
    struct wl_event_source *compartment_requests;
    // A dedicated virtual-only seat, captured by the local host over its private inherited fd.
    bool hosted_headless;
    int headless_host_fd;
    struct headless_host *headless_host;
    struct wlr_backend *headless_backend;
    struct wl_global *host_outputs;
    bool host_creating_output;
    struct wlr_screencopy_manager_v1 *host_screencopy;
    struct wlr_virtual_pointer_manager_v1 *host_pointer;
    struct wlr_virtual_keyboard_manager_v1 *host_keyboard;
    struct wl_listener new_host_pointer, new_host_keyboard;
    const char *portal_launcher, *portal_backend;
    // The Print key helper and the capture globals only it can see.
    const char *screenshot_tool;
    const char *settings_app;
    struct wl_client *settings_client;
    struct wl_listener settings_client_destroy;
    struct wlr_ext_output_image_capture_source_manager_v1 *screenshot_source;
    struct wlr_ext_image_copy_capture_manager_v1 *screenshot_copy;
    struct wl_client *screenshot_client;
    struct wl_listener screenshot_client_destroy;
    struct wlr_ext_output_image_capture_source_manager_v1 *portal_output_source;
    struct wlr_ext_image_copy_capture_manager_v1 *portal_copy;
    struct wl_global *portal_indicator_manager;
    struct wlr_xdg_output_manager_v1 *output_manager;
    struct wl_client *portal_client;
    struct wl_listener portal_client_destroy;
    pid_t portal_pid;
    bool portal_restart_pending;
    pid_t locker_pid, panel_pid, notifications_pid, polkit_agent_pid;
    pid_t audio_pid;
    struct wl_event_source *audio_timer, *volume_repeat_timer;
    struct device *volume_repeat_device;
    uint32_t volume_repeat_key;
    unsigned audio_queue[16];
    size_t audio_pending;
    pid_t desktop_session_pid, session_menu_pid;
    pid_t activation_pid;
    bool activation_ready;
    struct wl_event_source *activation_timer;
    int desktop_session_status;
    struct layer *focused_layer;
    struct wlr_session_lock_manager_v1 *lock_manager;
    struct wl_client *lock_client;
    struct wl_client *panel_client;
    // The desktop session's channel for a fresh private connection after a shell restart (private_reconnect.h).
    int private_channel;
    struct wl_event_source *private_channel_source;
    struct private_reconnect private_reconnect;
    struct wl_global *shell_lock_global;
    struct wl_list shell_lock_resources;
    struct workspace_server *workspaces;
    // Virtual desktops (tracker #1017, K7): `workspace` and each window's `workspace` are positions in this list.
    struct virtual_desktops *desktops;
    struct virtual_desktops_listener desktops_listener;
    struct kwin_virtual_desktops *desktops_dbus;
    struct wlr_foreign_toplevel_manager_v1 *taskbar;
    struct wlr_session_lock_v1 *lock;
    bool locked, lock_acknowledged, untracked_output;
    size_t unmanaged_enabled_outputs;
    bool locker_recovery_attempted;
    bool sleep_veil, resume_locker_pending;
    bool require_direct_logind;
    struct wl_listener new_output, new_input, new_toplevel, new_popup;
    struct wl_listener new_decoration;
    struct wlr_xdg_activation_v1 *activation;
    struct wl_listener new_activation_token, request_activation;
    struct wl_listener new_layer, layout_change;
    struct wl_listener new_lock, lock_surface, lock_unlock, lock_destroy, lock_client_destroy;
    struct wl_listener panel_client_destroy;
    struct wl_listener motion, absolute_motion, button, axis, frame, set_cursor, set_selection;
    struct wl_listener set_cursor_shape;
    struct wl_listener set_primary_selection;
    struct wl_listener request_start_drag;
    struct wl_listener start_drag, drag_icon_destroy;
    struct wlr_scene_tree *drag_icon;
};

struct output {
    struct server *server;
    struct wlr_output *handle;
    struct wlr_box usable;
    struct wlr_scene_tree *portal_indicator;
    struct wlr_scene_rect *portal_edges[4];
    size_t portal_capture_count;
    struct wl_list link;
    struct output_order_entry order_entry;
    uint32_t lock_frame_seq;
    bool lock_frame_pending, lock_frame_presented, deferred_enable;
    // Blanked by a DPMS request. The wlr_output is disabled but the display
    // stays in the layout and its windows stay where they are.
    bool dpms_off;
    // What the display was when it was blanked: saved layouts count it as on with this state, and waking goes back
    // to this mode (tracker #1040, item 03).
    struct {
        bool valid;
        int x, y;
        int32_t width, height, refresh;
        float scale;
        int transform;
    } blank_state;
    // Switched off because the lid is closed and another display is in use.
    bool lid_disabled;
    int lid_x, lid_y;
    char tile_uuid[64];               // KWin's name for this display in kwinrc [Tiling]; empty until looked up
    struct wl_listener frame, present, request_state, destroy;
};

struct tile_layout {
    char desktop[VIRTUAL_DESKTOP_ID_SIZE];
    char output[64];
    struct custom_tiles tiles;
    bool dirty;
};

struct device {
    struct server *server;
    struct wlr_input_device *handle;
    struct wl_list link;
    bool host_keymap;
    uint32_t swallowed_shortcuts;
    uint32_t switching_swallowed; // piece C's keys (switching_shortcut) whose release is the compositor's
    uint8_t overview_keys[32];    // keys pressed while the overview was open, whose releases stay with it
    bool touch_output_unavailable;
    bool switcher_touch_active, switcher_touch_picking, switcher_touch_invalid, switcher_touch_moved;
    int32_t switcher_touch_id;
    uint32_t switcher_touch_time;
    unsigned switcher_touch_epoch;
    double switcher_touch_x, switcher_touch_y, switcher_touch_last_x, switcher_touch_last_y;
    struct wl_listener key, modifiers, destroy;
    struct wl_listener touch_down, touch_up, touch_motion, touch_cancel, touch_frame;
};

// A pen tablet (a pen digitizer on the screen, or a drawing tablet), handed to
// windows through zwp_tablet_v2 as KWin's TabletInputFilter does.
struct pen_tablet {
    struct server *server;
    struct wlr_input_device *handle;
    struct wlr_tablet_v2_tablet *v2;
    struct wl_list link;
    bool output_unavailable;
    struct wl_listener axis, proximity, tip, button, destroy;
};

// One pen (or eraser) of a tablet, kept as wlr_tablet_tool.data.
struct pen_tool {
    struct server *server;
    struct wlr_tablet_v2_tablet_tool *v2;
    struct pen_tablet *tablet;          // the tablet it was last seen on
    double x, y;                        // last position on the tablet, 0..1
    struct wlr_scene_node *node;        // the surface's node while the tip is down
    double clip_x, clip_y;
    struct wl_listener tool_destroy, node_destroy, set_cursor;
};

// A switch device (lid, tablet mode). It only counts for the form factor once
// it has reported a tablet-mode state.
struct tablet_switch {
    struct server *server;
    struct wl_list link;
    bool reported, on, lid_closed;
    struct wl_listener toggle, destroy;
};

// One zwp_text_input_v3 object. The compositor hands it keyboard focus the way
// the seat does and tells the virtual keyboard state whether the focused client
// has enabled text input.
struct text_input {
    struct server *server;
    struct wlr_text_input_v3 *input;
    struct wl_list link;
    struct wl_listener commit, disable, destroy;
};

struct touch_contact {
    struct device *device;
    struct wlr_scene_node *node;
    struct wl_list link;
    struct wl_listener node_destroy, surface_unmap;
    int32_t device_id, seat_id;
    double clip_x, clip_y;
};

struct child_process {
    struct wl_list link;
    pid_t pid;
    const char *open_home_command;
    bool audio_shortcut;
    struct window_share *share;
    struct compartment_view *compartment_view;
    bool input_method;
};

struct window_size_limits {
    int32_t min_width, min_height, max_width, max_height;
};

struct window_identity {
    const char *title, *app_id;
};

struct window_ops {
    struct wlr_box (*get_geometry)(const struct window *window);
    struct window_size_limits (*get_limits)(const struct window *window);
    void (*request_size)(struct window *window, int width, int height);
    void (*request_resize_box)(struct window *window, const struct wlr_box *box);
    void (*set_position)(struct window *window, int x, int y);
    bool (*is_activated)(const struct window *window);
    void (*set_activated)(struct window *window, bool activated);
    struct window_identity (*get_identity)(const struct window *window);
    void (*request_close)(struct window *window);
    void (*set_suspended)(struct window *window, bool suspended);
    void (*set_minimized)(struct window *window, bool minimized);
    void (*set_maximized)(struct window *window, bool maximized);
    void (*set_fullscreen)(struct window *window, bool fullscreen);
    void (*schedule_configure)(struct window *window);
    struct wlr_output *(*fullscreen_output)(const struct window *window);
};

struct window {
    struct server *server;
    struct compartment_view *compartment_view;
    struct wlr_surface *surface;
    struct wlr_xdg_toplevel *handle;
    const struct window_ops *ops;
    struct wlr_scene_tree *tree;
    struct focus_target target;
    struct wl_list mapped_link;
    window_desktop_set desktops;              // the desktops it is on; empty = every desktop (piece E7)
    bool desktops_forced;                     // a window rule forces its desktops (Rules::checkDesktops)
    struct wlr_box restored;
    struct wlr_box configured_area;
    struct wlr_box keyboard_restore;          // saved when the on-screen keyboard appeared (keyboard_avoid.c)
    struct wlr_box keyboard_applied;          // what the keyboard last asked this window to be
    struct wlr_box resize_anchor;
    uint32_t resize_anchor_edges, resize_final_serial;
    bool hidden_by_show_desktop;
    bool resize_ending;
    bool maximized, fullscreen, minimized;
    // Quick tile (tiling.h): a half or quarter of the work area as KWin's QuickTileFlag bits, TILE_NONE when
    // floating or maximized. `restored` holds the floating box.
    uint32_t tile_mode;
    int custom_tile;                          // with TILE_CUSTOM: the tile in its desktop's layout on its display
    // Keep above / keep below others (KWin's "Keep Above Others", "Keep Below Others"): only reorders windows
    // among themselves, never above panels, fullscreen, the capture indicator, the prompt or the lock screen.
    bool keep_above, keep_below;
    // Set by window rules: kept off the task manager, or not closed by the window manager's own close actions.
    bool skip_taskbar, not_closeable;
    // KWin's internal id for the window, as the Window Rules page names it ("{...}"), made when it first maps.
    char uuid[40];
    bool fullscreen_moved;
    struct wlr_foreign_toplevel_handle_v1 *task;
    struct wl_listener map, unmap, commit, destroy, request_maximize, request_fullscreen, request_move;
    struct wl_listener request_resize;
    struct wl_listener request_minimize;
    struct wl_listener request_show_window_menu;
    struct wl_listener title_changed, app_id_changed;
    struct wl_listener task_activate, task_minimize, task_maximize, task_close, task_destroy;
    // Server-side decoration: the frame, which protocol asked for it, and the outer frame size last asked for
    // (0: the client's choice) so a change of borders keeps the frame the same size.
    struct decoration *decoration;
    bool decoration_press_active;  // the window was active when the press on its frame began
    bool no_border;                // "No Titlebar and Frame" (window menu, kwinrulesrc noborder)
    struct window_decoration *xdg_decoration;
    struct kde_decoration *kde_decoration;
    int frame_request_width, frame_request_height;
#if WLR_HAS_XWAYLAND
    struct wlr_xwayland_surface *xsurface;
    struct window *xwayland_popup_parent;
    bool xwayland_activated;
    struct wl_listener associate, dissociate, request_configure, set_geometry, set_override_redirect, tree_destroy;
    struct wl_listener set_decorations, set_window_type, request_skip_taskbar;
    struct wlr_scene_tree *xwayland_contents;  // the X11 surface's tree, inside the decoration frame
#endif
};

struct layer {
    struct server *server;
    struct output *output;
    struct wlr_layer_surface_v1 *handle;
    struct wlr_scene_layer_surface_v1 *scene;
    struct focus_target target;
    struct wl_list link;
    struct wl_listener map, unmap, commit, destroy, new_popup;
};

struct popup {
    struct server *server;
    struct wlr_xdg_popup *handle;
    struct wl_listener commit, reposition, destroy;
};

struct window_decoration {
    struct server *server;
    struct wlr_xdg_toplevel_decoration_v1 *handle;
    struct wl_list link;
    struct wl_listener request_mode, commit, destroy;
};

// org_kde_kwin_server_decoration, which GTK3 uses instead of xdg-decoration.
struct kde_decoration {
    struct server *server;
    struct wlr_server_decoration *handle;
    struct wl_listener mode, destroy;
};

struct idle_inhibitor_watch {
    struct server *server;
    struct wlr_idle_inhibitor_v1 *handle;
    struct wl_listener destroy;
};

struct lock_surface {
    struct server *server;
    struct wlr_session_lock_surface_v1 *handle;
    struct wlr_scene_tree *tree;
    uint32_t width, height;
    struct wl_list link;
    struct wl_listener map, unmap, destroy;
};

static void listen_wayland(struct wl_signal *signal, struct wl_listener *listener,
        wl_notify_func_t callback) {
    listener->notify = callback;
    wl_signal_add(signal, listener);
}

static struct output *output_for(struct server *server, const struct wlr_output *handle) {
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->handle == handle) {
            return output;
        }
    }
    return NULL;
}

static enum scene_layer layer_of(const struct layer *layer) {
    switch (layer->handle->current.layer) {
    case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND: return BACKGROUND;
    case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM: return BOTTOM;
    case ZWLR_LAYER_SHELL_V1_LAYER_TOP: return TOP;
    case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY: return OVERLAY;
    }
    return BOTTOM;
}

static void update_window_area(struct window *window);
static bool update_idle_inhibition(struct server *server);
static void recover_floating_windows(struct server *server);
static void apply_lid_policy(struct server *server);
static void apply_auto_rotation(struct server *server);
static void update_form_factor_inputs(struct server *server);
static void start_input_method(struct server *server);
static void update_input_panel(struct server *server);
static bool input_method_take_key(struct server *server, struct wlr_keyboard *keyboard,
    const struct wlr_keyboard_key_event *event);
static void input_method_grab_modifiers(struct server *server, struct wlr_keyboard *keyboard);
static void input_method_press(struct server *server, struct wlr_surface *surface);
static void input_method_forget_pending(struct server *server);
static void run_screen_edge_action(struct server *server, enum screen_edge_action action);
static char *read_config_text(const char *name);
static struct wl_client *xwayland_client(struct server *server);
static bool xwayland_sharing_allowed(struct server *server);
static void xwayland_settings_reload(void *data);
static bool input_panel_should_show(struct server *server);
static bool input_method_exited(struct server *server, pid_t pid, bool crashed);
static void nightlight_apply(struct server *server, bool force);
static bool output_is_internal_panel(const struct wlr_output *handle);
static bool place_shell_applet_popup(struct window *window);
static void sync_taskbar_windows(struct server *server);
static void sync_taskbar_window(struct window *window);
static void stop_capture(struct window_share *share);

static struct window_share *share_for_window(struct server *server, const struct window *window) {
    for (size_t i = 0; window && i < server->share_count; i++) {
        if (server->shares[i].window == window) {
            return &server->shares[i];
        }
    }
    return NULL;
}

static bool any_active_share(const struct server *server) {
    for (size_t i = 0; i < server->share_count; i++) {
        if (server->shares[i].window) {
            return true;
        }
    }
    return false;
}

static void stop_all_shares(struct server *server) {
    for (size_t i = 0; i < server->share_count; i++) {
        stop_capture(&server->shares[i]);
    }
}
static void stop_portal(struct server *server);

static void reset_portal_for_output_change(struct server *server) {
    // A replacement backend starts without any of the previous output grants.
    server->portal_restart_pending = !server->locked && server->portal_pid != 0;
    stop_portal(server);
}
static void update_portal_indicators(struct server *server);
static void start_screenshot(struct server *server);
static void update_snap_preview(struct server *server);
static void open_settings_page(struct server *server, const char *page);
static void hide_snap_preview(struct server *server);

static struct wlr_box window_layout_box(const struct window *window) {
    struct wlr_box box = window->ops->get_geometry(window);
    box.x = window->tree->node.x;
    box.y = window->tree->node.y;
    return box;
}

static int64_t box_output_overlap(const struct wlr_box geometry, const struct output *output) {
    if (!output->handle->enabled || !wlr_output_layout_get(output->server->layout, output->handle)) return 0;
    struct wlr_box bounds;
    wlr_output_layout_get_box(output->server->layout, output->handle, &bounds);
    const int64_t left = geometry.x > bounds.x ? geometry.x : bounds.x;
    const int64_t top = geometry.y > bounds.y ? geometry.y : bounds.y;
    const int64_t geometry_right = (int64_t)geometry.x + geometry.width;
    const int64_t geometry_bottom = (int64_t)geometry.y + geometry.height;
    const int64_t bounds_right = (int64_t)bounds.x + bounds.width;
    const int64_t bounds_bottom = (int64_t)bounds.y + bounds.height;
    const int64_t right = geometry_right < bounds_right ? geometry_right : bounds_right;
    const int64_t bottom = geometry_bottom < bounds_bottom ? geometry_bottom : bounds_bottom;
    return right > left && bottom > top ? (right - left) * (bottom - top) : 0;
}

static bool box_intersects_output(const struct wlr_box geometry, const struct output *output) {
    return box_output_overlap(geometry, output) > 0;
}

static struct wlr_box window_display_geometry(const struct window *window) {
    const struct wlr_box configured = window->configured_area;
    return (window->fullscreen || window->maximized) && configured.width > 0 && configured.height > 0
        ? configured : window_layout_box(window);
}

static bool capture_window_on_output(const struct window *window) {
    struct server *server = window->server;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (box_intersects_output(window_layout_box(window), output)) {
            return true;
        }
    }
    return false;
}

static void check_capture_output(struct server *server) {
    for (size_t i = 0; i < server->share_count; i++) {
        struct window_share *share = &server->shares[i];
        if (share->window && !capture_window_on_output(share->window)) {
            stop_capture(share);
        }
    }
}
static void maximize_window(struct window *window, bool maximize);
static void sync_decoration(struct window *window);
static void forget_decoration_pointer(struct window *window);
static void adopt_kde_decoration(struct window *window);
static void cancel_decoration_press(struct server *server);
static void set_window_no_border(struct window *window, bool no_border);
static bool window_server_side(const struct window *window);
static void show_window_menu(struct server *server, struct window *window, int x, int y);
static bool run_mouse_command(struct server *server, struct window *window, enum window_mouse_command command);
static bool run_window_operation(struct window *window, enum window_operation operation);
static struct decoration_extents frame_extents(const struct window *window);
#if WLR_HAS_XWAYLAND
static void configure_xwayland(struct window *window, int x, int y, int width, int height);
#endif
static void position_window(struct window *window, int x, int y);
static void xdg_window_request_size(struct window *window, int width, int height);

static struct wlr_surface *popup_root_surface(struct wlr_surface *surface) {
    while (surface) {
        surface = wlr_surface_get_root_surface(surface);
#if WLR_HAS_XWAYLAND
        struct wlr_xwayland_surface *xsurface = wlr_xwayland_surface_try_from_wlr_surface(surface);
        struct window *xwindow = xsurface ? xsurface->data : NULL;
        if (xwindow && xwindow->xwayland_popup_parent) {
            return xwindow->xwayland_popup_parent->surface;
        }
#endif
        struct wlr_xdg_surface *xdg = wlr_xdg_surface_try_from_wlr_surface(surface);
        if (!xdg || xdg->role != WLR_XDG_SURFACE_ROLE_POPUP || !xdg->popup) {
            return surface;
        }
        surface = xdg->popup->parent;
    }
    return NULL;
}

static int layer_reservation(int extent, int32_t zone, int32_t margin) {
    const int64_t requested = (int64_t)zone + margin;
    if (requested <= 0 || extent <= 0) return 0;
    return requested >= extent ? extent : (int)requested;
}

static void configure_layer(struct layer *layer, const struct wlr_box *full,
        struct wlr_box *usable) {
    const struct wlr_layer_surface_v1_state *state = &layer->handle->current;
    if (!state->exclusive_edge || state->exclusive_zone <= 0 || !layer->handle->surface->mapped) {
        wlr_scene_layer_surface_v1_configure(layer->scene, full, usable);
        return;
    }

    // wlroots 0.19 sizes and places the surface correctly, but the scene helper
    // reserves space using only the old anchor rules. Apply the v5 edge once.
    struct wlr_box positioning = *usable;
    wlr_scene_layer_surface_v1_configure(layer->scene, full, &positioning);
    const enum wlr_edges edge = wlr_layer_surface_v1_get_exclusive_edge(layer->handle);
    switch (edge) {
    case WLR_EDGE_TOP: {
        int height = layer_reservation(usable->height, state->exclusive_zone, state->margin.top);
        usable->y += height;
        usable->height -= height;
        break;
    }
    case WLR_EDGE_BOTTOM:
        usable->height -= layer_reservation(usable->height, state->exclusive_zone, state->margin.bottom);
        break;
    case WLR_EDGE_LEFT: {
        int width = layer_reservation(usable->width, state->exclusive_zone, state->margin.left);
        usable->x += width;
        usable->width -= width;
        break;
    }
    case WLR_EDGE_RIGHT:
        usable->width -= layer_reservation(usable->width, state->exclusive_zone, state->margin.right);
        break;
    default:
        break;
    }
}

// The displays as they stand, for the screen edges (piece E of tracker #1017).
static void update_screen_edge_layout(struct server *server) {
    struct screen_edge_box displays[SCREEN_EDGES_MAX_ZONES / 8];
    size_t count = 0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (count == sizeof(displays) / sizeof(displays[0])) break;
        if (!output->handle->enabled) continue;
        struct wlr_box bounds;
        wlr_output_layout_get_box(server->layout, output->handle, &bounds);
        if (bounds.width <= 0 || bounds.height <= 0) continue;
        displays[count++] = (struct screen_edge_box){bounds.x, bounds.y, bounds.width, bounds.height};
    }
    screen_edges_set_displays(&server->screen_edges, displays, count);
}

static void arrange_layers(struct server *server) {
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        struct wlr_box full;
        wlr_output_layout_get_box(server->layout, output->handle, &full);
        output->usable = full;
        for (int pass = 0; pass < 2; pass++) {
            for (int z = OVERLAY; z >= BACKGROUND; z--) {
                struct layer *layer;
                wl_list_for_each(layer, &server->layer_surfaces, link) {
                    if (layer->output != output || !layer->handle->initialized
                            || (int)layer_of(layer) != z) {
                        continue;
                    }
                    bool mapped = layer->handle->surface->mapped;
                    bool reserves_space = mapped && layer->handle->current.exclusive_zone > 0;
                    if (reserves_space == (pass == 0)) {
                        const bool present = output->handle->enabled || output->dpms_off;
                        wlr_scene_node_set_enabled(&layer->scene->tree->node, present);
                        if (!present) {
                            struct wlr_surface *pointer = server->seat->pointer_state.focused_surface;
                            if (popup_root_surface(pointer) == layer->handle->surface) {
                                wlr_seat_pointer_end_grab(server->seat);
                                wlr_seat_pointer_clear_focus(server->seat);
                            }
                            continue;
                        }
                        // Unmapped layers still need an initial configure, but
                        // their exclusive zones only take effect when visible.
                        struct wlr_box usable = output->usable;
                        configure_layer(layer, &full, mapped ? &output->usable : &usable);
                    }
                }
            }
        }
    }
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window->maximized || window->fullscreen || window->tile_mode) {
            update_window_area(window);
        }
    }
    update_screen_edge_layout(server);
}

static void arrange_lock_surfaces(struct server *server) {
    struct lock_surface *surface;
    wl_list_for_each(surface, &server->lock_surfaces, link) {
        struct output *output = output_for(server, surface->handle->output);
        if (!output || !output->handle->enabled) {
            wlr_scene_node_set_enabled(&surface->tree->node, false);
            continue;
        }
        struct wlr_box bounds;
        wlr_output_layout_get_box(server->layout, output->handle, &bounds);
        if (bounds.width <= 0 || bounds.height <= 0) {
            wlr_scene_node_set_enabled(&surface->tree->node, false);
            continue;
        }
        wlr_scene_node_set_position(&surface->tree->node, bounds.x, bounds.y);
        const struct wlr_box clip = {.width = bounds.width, .height = bounds.height};
        wlr_scene_subsurface_tree_set_clip(&surface->tree->node, &clip);
        wlr_scene_node_set_enabled(&surface->tree->node, true);
        if (surface->width != (uint32_t)bounds.width || surface->height != (uint32_t)bounds.height) {
            surface->width = bounds.width;
            surface->height = bounds.height;
            wlr_session_lock_surface_v1_configure(surface->handle, surface->width, surface->height);
        }
    }
}

static void cancel_touches(struct server *server);
static void cancel_window_touches(struct window *window);
static void release_layer_focus(struct layer *layer);
static void finish_window_grab(struct server *server);
static bool prompt_up(const struct server *server);
static void prompt_refresh(struct server *server);
static bool prompt_key(struct server *server, struct wlr_keyboard *keyboard, const struct wlr_keyboard_key_event *event);
static void close_tile_editor(struct server *server);
static bool tile_editor_handle_key(struct server *server, struct wlr_keyboard *keyboard,
    const struct wlr_keyboard_key_event *event);
static bool window_menu_handle_key(struct server *server, struct wlr_keyboard *keyboard,
    const struct wlr_keyboard_key_event *event);
static void window_menu_hide(struct server *server);
static void finish_window_pick(struct server *server, bool pick);
static void prompt_press(struct server *server, double lx, double ly);
static int prompt_timer_tick(void *data);
static bool shot_pick_up(const struct server *server);
static void shot_pick_abort(struct server *server);
static void apply_window_rules(struct window *window, bool initial);
static void remember_window_rules(struct window *window, bool closing);
static void shot_pick_pointer(struct server *server);
static void shot_pick_press(struct server *server, uint32_t button, bool pressed);
static void shot_pick_touch(struct server *server, double lx, double ly);
static bool shot_pick_handle_key(struct server *server, struct wlr_keyboard *keyboard,
    const struct wlr_keyboard_key_event *event);

static void clear_pointer_constraint(struct server *server) {
    struct wlr_pointer_constraint_v1 *constraint = server->pointer_constraint;
    if (!constraint) return;
    server->pointer_constraint = NULL;
    wl_list_remove(&server->pointer_constraint_destroy.link);
    wl_list_remove(&server->pointer_constraint_surface_commit.link);
    wlr_pointer_constraint_v1_send_deactivated(constraint);
}

// Highlight Windows (KWin's highlightwindow effect, ghost opacity 0): while the switcher is up only the
// selected window shows, even when it is minimized. Other windows are hidden, not faded, so the effects'
// own overlays (dim inactive) go with them. NULL puts every window back as it was.
static void highlight_switcher_window(struct server *server, struct window *selected) {
    for (size_t i = 0; i < server->switcher_hidden_count; i++) {
        wlr_scene_node_set_enabled(&server->switcher_hidden[i]->tree->node, true);
    }
    server->switcher_hidden_count = 0;
    if (server->switcher_lit_forced && server->switcher_lit) {
        wlr_scene_node_set_enabled(&server->switcher_lit->tree->node, false);
    }
    server->switcher_lit_forced = false;
    server->switcher_lit = selected;
    if (!selected) return;
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window == selected || !window->tree->node.enabled
                || server->switcher_hidden_count == SWITCHER_MAX_HIDDEN) continue;
        wlr_scene_node_set_enabled(&window->tree->node, false);
        server->switcher_hidden[server->switcher_hidden_count++] = window;
    }
    if (!selected->tree->node.enabled) {
        wlr_scene_node_set_enabled(&selected->tree->node, true);
        server->switcher_lit_forced = true;
    }
}

static void cancel_switcher(struct server *server) {
    server->switcher_epoch++;
    if (server->switcher_lit) highlight_switcher_window(server, NULL);
    server->switcher_touch_output = NULL;
    server->switcher_device = NULL;
    server->switcher_count = 0;
    server->switcher_shown = false;
    server->switcher_modifier = 0;
    if (server->switcher_delay) wl_event_source_timer_update(server->switcher_delay, 0);
    if (server->switcher_view) {
        switcher_view_destroy(server->switcher_view);
        server->switcher_view = NULL;
    }
    if (server->switcher_surface) {
        wlr_scene_node_destroy(&server->switcher_surface->node);
        server->switcher_surface = NULL;
    }
}

static void cancel_switcher_for_window(struct window *window) {
    struct server *server = window->server;
    // A window hidden by Highlight Windows that goes away is simply forgotten.
    for (size_t i = 0; i < server->switcher_hidden_count; i++) {
        if (server->switcher_hidden[i] == window) {
            server->switcher_hidden[i] = server->switcher_hidden[--server->switcher_hidden_count];
            break;
        }
    }
    if (server->switcher_lit == window) cancel_switcher(server);
    for (size_t i = 0; i < server->switcher_count; i++) {
        if (server->switcher_windows[i] == window) {
            cancel_switcher(server);
            return;
        }
    }
}

static void cancel_layout_gestures(struct server *server) {
    overview_close(server->overview);
    cancel_switcher(server);
    clear_pointer_constraint(server);
    cancel_touches(server);
    finish_window_grab(server);
    // A resize configure can still be in flight after the grab has ended.
    // Its anchor uses coordinates from the previous output layout.
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        window->resize_anchor_edges = WLR_EDGE_NONE;
        window->resize_ending = false;
    }
}

static void layout_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, layout_change);
    cancel_layout_gestures(server);
    check_capture_output(server);
    update_portal_indicators(server);
    arrange_layers(server);
    recover_floating_windows(server);
    sync_taskbar_windows(server);
    arrange_lock_surfaces(server);
    // Screens came or went: forced positions and screens hold, so a window forced to a screen returns with it.
    if (server->window_rules.count && !server->locked) {
        struct window *window, *next;
        wl_list_for_each_safe(window, next, &server->mapped_windows, mapped_link) {
            apply_window_rules(window, false);
        }
    }
}

static bool lock_frames_presented(struct server *server) {
    if (!server->locked || server->untracked_output || server->unmanaged_enabled_outputs) {
        return false;
    }
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->handle->enabled && !output->lock_frame_presented) {
            return false;
        }
    }
    return true;
}

bool sleep_veil_ready(struct server *server) {
    return server->sleep_veil && lock_frames_presented(server);
}

static void acknowledge_lock(struct server *server) {
    if (!server->lock || server->lock_acknowledged || !lock_frames_presented(server)) {
        return;
    }
    server->lock_acknowledged = true;
    wlr_session_lock_v1_send_locked(server->lock);
}

static int64_t a11y_now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void schedule_all_frames(struct server *server) {
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->handle->enabled) wlr_output_schedule_frame(output->handle);
    }
}

// What the accessibility pass draws on this output (a11y_effects.h); keeps frames coming while
// the zoom animates or the visual bell flashes.
static void build_a11y_frame(struct output *output, struct a11y_frame *frame) {
    struct server *server = output->server;
    const int64_t now = a11y_now_ms();
    const bool animating = a11y_update(&server->a11y, &server->a11y_settings, now);
    struct wlr_box box, all;
    wlr_output_layout_get_box(server->layout, output->handle, &box);
    wlr_output_layout_get_box(server->layout, NULL, &all);
    a11y_build_frame(&server->a11y, &server->a11y_settings,
        (struct a11y_rect){box.x, box.y, box.width, box.height}, (struct a11y_rect){all.x, all.y, all.width, all.height},
        (int)output->handle->transform, (struct a11y_point){server->cursor->x, server->cursor->y}, now, frame);
    if (animating || now < server->a11y.bell_until_ms) wlr_output_schedule_frame(output->handle);
}

// Settings for zoom, magnifier, invert and colour correction from the effects state (kwinrc,
// or loadEffect/unloadEffect), and the visual bell from kaccessrc.
static void a11y_load_settings(struct server *server) {
    struct a11y_settings settings;
    a11y_settings_defaults(&settings);
    if (server->effects) {
        const struct effects_config *config = effects_scene_config(server->effects);
        settings.zoom = effects_scene_is_loaded(server->effects, EFFECT_ZOOM);
        settings.magnifier = effects_scene_is_loaded(server->effects, EFFECT_MAGNIFIER);
        settings.colorblind = effects_scene_is_loaded(server->effects, EFFECT_COLORBLINDNESS);
        settings.invert = effects_scene_is_loaded(server->effects, EFFECT_INVERT);
        settings.zoom_factor = config->zoom_factor;
        settings.tracking = config->zoom_tracking;
        settings.lens_width = config->magnifier_width;
        settings.lens_height = config->magnifier_height;
        settings.colorblind_mode = config->colorblind_mode;
        settings.colorblind_intensity = config->colorblind_intensity;
        settings.duration_factor = config->duration_factor;
    }
    char *kaccessrc = effects_config_text("kaccessrc");
    a11y_settings_parse_bell(&settings, kaccessrc);
    free(kaccessrc);
    if (!settings.zoom && !settings.magnifier) {
        server->a11y.zoom = server->a11y.target = server->a11y.source = 1.0;
    }
    if (!settings.invert) server->a11y.inverted = false;
    server->a11y_settings = settings;
    schedule_all_frames(server);
}

static void effects_loaded_changed(void *data, enum effect_id id) {
    (void)id;
    struct server *server = data;
    a11y_load_settings(server);
    blur_manager_refresh(server->blur);
}

static bool blur_effect_loaded(void *data, enum effect_id id) {
    const struct server *server = data;
    return server->effects && effects_scene_is_loaded(server->effects, id);
}

static const struct effects_config *blur_effects_config(void *data) {
    const struct server *server = data;
    return server->effects ? effects_scene_config(server->effects) : NULL;
}

// Zoom and invert keys (KWin's defaults: Meta+= / Meta++, Meta+-, Meta+0, Ctrl+Meta+I). Their
// releases are swallowed too, so the focused client never sees half a shortcut.
static bool a11y_key(struct device *device, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    struct server *server = device->server;
    for (size_t i = 0; i < server->a11y_swallowed_count; i++) {
        if (server->a11y_swallowed[i] != event->keycode) continue;
        if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
            server->a11y_swallowed[i] = server->a11y_swallowed[--server->a11y_swallowed_count];
        }
        return true;
    }
    if (event->state != WL_KEYBOARD_KEY_STATE_PRESSED || !keyboard->keymap || !keyboard->xkb_state
            || !a11y_render_available(server->a11y_render)) {
        return false;
    }
    const xkb_keycode_t code = event->keycode + 8;
    const xkb_layout_index_t layout = xkb_state_key_get_layout(keyboard->xkb_state, code);
    const xkb_keysym_t *symbols = NULL;
    const int count = xkb_keymap_key_get_syms_by_level(keyboard->keymap, code, layout, 0, &symbols);
    const uint32_t keysym = count > 0 ? symbols[0] : 0;
    // A11Y_MOD_* use wlroots' modifier bit values.
    const enum a11y_action action = a11y_shortcut(wlr_keyboard_get_modifiers(keyboard), keysym);
    const struct a11y_settings *settings = &server->a11y_settings;
    if (action == A11Y_ACTION_NONE || (action == A11Y_ACTION_INVERT && !settings->invert)
            || (action != A11Y_ACTION_INVERT && !settings->zoom && !settings->magnifier)) {
        return false;
    }
    a11y_apply(&server->a11y, settings, action, (struct a11y_point){server->cursor->x, server->cursor->y},
        a11y_now_ms());
    if (server->a11y_swallowed_count < sizeof(server->a11y_swallowed) / sizeof(server->a11y_swallowed[0])) {
        server->a11y_swallowed[server->a11y_swallowed_count++] = event->keycode;
    }
    schedule_all_frames(server);
    return true;
}

static void output_frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *output = wl_container_of(listener, output, frame);
    if (!output->handle->enabled) {
        return;
    }
    update_idle_inhibition(output->server);
    struct wlr_scene_output *view = wlr_scene_get_scene_output(output->server->scene, output->handle);
    const bool track = view && output->server->locked && !output->lock_frame_presented
        && !output->lock_frame_pending && wlr_scene_output_needs_frame(view);
    if (track) {
        output->lock_frame_pending = true;
        output->lock_frame_seq = output->handle->commit_seq + 1;
    }
    blur_manager_output_frame(output->server->blur, output->handle);
    struct a11y_frame a11y_frame;
    build_a11y_frame(output, &a11y_frame);
    bool committed;
    if (view && a11y_render_wants(output->server->a11y_render, view, output->handle, &a11y_frame)) {
        committed = a11y_render_commit(output->server->a11y_render, view, output->handle, &a11y_frame);
    } else {
        committed = view && wlr_scene_output_commit(view, NULL);
    }
    if (committed) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        wlr_scene_output_send_frame_done(view, &now);
    } else if (track) {
        output->lock_frame_pending = false;
        wlr_output_schedule_frame(output->handle);
    }
}

static void output_present(struct wl_listener *listener, void *data) {
    struct output *output = wl_container_of(listener, output, present);
    const struct wlr_output_event_present *event = data;
    if (!output->handle->enabled || !output->server->locked || !output->lock_frame_pending
            || event->commit_seq != output->lock_frame_seq) {
        return;
    }
    output->lock_frame_pending = false;
    if (event->presented) {
        output->lock_frame_presented = true;
        acknowledge_lock(output->server);
    } else {
        wlr_output_schedule_frame(output->handle);
    }
}

static void log_output_configuration(struct server *server, struct wlr_output *output) {
    struct wlr_box bounds;
    wlr_output_layout_get_box(server->layout, output, &bounds);
    wlr_log(WLR_INFO, "Display %s: mode=%dx%d@%d, scale=%.2f, transform=%d, logical=%dx%d at %d,%d",
        output->name, output->width, output->height, output->refresh, output->scale,
        (int)output->transform, bounds.width, bounds.height, bounds.x, bounds.y);
}

static void output_request_state(struct wl_listener *listener, void *data) {
    struct output *output = wl_container_of(listener, output, request_state);
    const struct wlr_output_event_request_state *event = data;
    const bool changes_enabled = (event->state->committed & WLR_OUTPUT_STATE_ENABLED) != 0;
    if (output->server->locked &&
            (event->state->committed & (WLR_OUTPUT_STATE_BUFFER | WLR_OUTPUT_STATE_LAYERS))) {
        wlr_log(WLR_ERROR, "Refusing a backend buffer or layer update for locked output %s", output->handle->name);
        return;
    }
    if (output->server->locked && output->deferred_enable) {
        // A newly attached output stays off until unlock unless the backend
        // explicitly cancels its deferred enable.
        if (!changes_enabled || event->state->enabled) {
            return;
        }
        output->deferred_enable = false;
    }
    const bool waking_locked_output = output->server->locked && changes_enabled &&
        event->state->enabled && !output->handle->enabled;
    bool committed;
    if (waking_locked_output) {
        // The desktop layers are hidden. Submit a fresh buffer with the enable
        // so waking the connector cannot scan out a pre-lock desktop buffer.
        struct wlr_scene_output *view = wlr_scene_get_scene_output(output->server->scene, output->handle);
        if (view) wlr_damage_ring_add_whole(&view->damage_ring);
        struct wlr_output_state state;
        wlr_output_state_init(&state);
        committed = view && wlr_output_state_copy(&state, event->state) &&
            wlr_scene_output_build_state(view, &state, NULL) &&
            (state.committed & WLR_OUTPUT_STATE_BUFFER) && state.buffer &&
            wlr_output_commit_state(output->handle, &state);
        wlr_output_state_finish(&state);
    } else {
        committed = wlr_output_commit_state(output->handle, event->state);
    }
    if (!committed) {
        wlr_log(WLR_ERROR, "Could not apply requested state for %s", output->handle->name);
        return;
    }
    if (output->dpms_off && output->handle->enabled) {
        output->dpms_off = false;
        if (output->server->dpms) {
            dpms_output_changed(output->server->dpms, output);
        }
    }
    if (!output->server->locked && changes_enabled) {
        // A fresh backend decision supersedes an enable that failed at unlock.
        output->deferred_enable = false;
    }
    output_order_update(output->server->output_order, &output->order_entry,
        output->handle->name, output->handle->global != NULL, output->handle->enabled);
    const uint32_t geometry_fields = WLR_OUTPUT_STATE_MODE | WLR_OUTPUT_STATE_SCALE
        | WLR_OUTPUT_STATE_TRANSFORM | WLR_OUTPUT_STATE_ENABLED;
    bool geometry_changed = (event->state->committed & geometry_fields) != 0;
    if (!output->handle->enabled || geometry_changed) {
        output->lock_frame_pending = false;
        output->lock_frame_presented = false;
    }
    check_capture_output(output->server);
    if (geometry_changed) {
        if (output->handle->enabled) {
            log_output_configuration(output->server, output->handle);
        }
        update_portal_indicators(output->server);
        // The absolute touch mapping can change without a layout move.
        cancel_layout_gestures(output->server);
        arrange_layers(output->server);
        recover_floating_windows(output->server);
        struct layer *focused = output->server->focused_layer;
        if (!output->handle->enabled && focused && focused->output == output) {
            release_layer_focus(focused);
        }
    }
    arrange_lock_surfaces(output->server);
    if (waking_locked_output) {
        struct wlr_scene_output *view = wlr_scene_get_scene_output(output->server->scene, output->handle);
        if (view) wlr_damage_ring_add_whole(&view->damage_ring);
    }
    if (output->handle->enabled && output->server->locked && !output->lock_frame_presented) {
        wlr_output_schedule_frame(output->handle);
    }
    sync_taskbar_windows(output->server);
    acknowledge_lock(output->server);
}

// Follows a display arrangement change made through kde_output_management_v2.
static void output_arrangement_applied(struct output *output) {
    struct server *server = output->server;
    output_order_update(server->output_order, &output->order_entry,
        output->handle->name, output->handle->global != NULL, output->handle->enabled);
    output->lock_frame_pending = false;
    output->lock_frame_presented = false;
    check_capture_output(server);
    if (output->handle->enabled) {
        log_output_configuration(server, output->handle);
    }
    update_portal_indicators(server);
    nightlight_apply(server, true);
    update_form_factor_inputs(server);
    cancel_layout_gestures(server);
    arrange_layers(server);
    recover_floating_windows(server);
    struct layer *focused = server->focused_layer;
    if (!output->handle->enabled && focused && focused->output == output) {
        release_layer_focus(focused);
    }
    arrange_lock_surfaces(server);
    sync_taskbar_windows(server);
    acknowledge_lock(server);
}


// ------------------------------------------------ saved layouts per set of outputs
// After KWin's OutputConfigurationStore (see output_setups.h). What the user last chose for a
// set of connected displays is stored by the compositor and comes back when the same set is
// connected again. A set it has not seen keeps the compositor's own placement.

static bool lid_is_closed(const struct server *server);

struct setups_snapshot {
    struct server *server;
    struct setup_output outputs[SETUPS_MAX_OUTPUTS];
    struct setup_state current[SETUPS_MAX_OUTPUTS];
    char names[SETUPS_MAX_OUTPUTS][64];
    bool blanked[SETUPS_MAX_OUTPUTS];
    size_t count;
};

static void setups_visit(void *data, const struct output_management_info *info) {
    struct setups_snapshot *snapshot = data;
    if (snapshot->count == SETUPS_MAX_OUTPUTS) return;
    const size_t i = snapshot->count++;
    struct setup_output *out = &snapshot->outputs[i];
    memset(out, 0, sizeof(*out));
    if (info->make[0] || info->model[0] || info->serial[0]) {
        snprintf(out->id, sizeof(out->id), "%s-%s-%s", info->make, info->model, info->serial);
    } else {
        snprintf(out->id, sizeof(out->id), "%s", info->name);
    }
    out->internal = info->internal;
    out->can_disable = true;
    out->width_mm = info->physical_width_mm;
    out->height_mm = info->physical_height_mm;
    out->laptop_lid = info->internal;
    for (size_t m = 0; m < info->mode_count && out->mode_count < SETUPS_MAX_MODES; m++) {
        out->modes[out->mode_count++] = (struct setup_mode){info->modes[m].width, info->modes[m].height,
            info->modes[m].refresh, info->modes[m].preferred};
    }
    snprintf(snapshot->names[i], sizeof(snapshot->names[i]), "%s", info->name);
    snapshot->current[i] = (struct setup_state){.enabled = info->enabled, .x = info->x, .y = info->y,
        .width = info->width, .height = info->height, .refresh = info->refresh, .scale = info->scale,
        .transform = info->transform, .vrr = info->vrr_policy, .priority = info->priority};
    // A display blanked by DPMS is on as far as layouts go: it counts with the state it had when it was blanked.
    struct output *output;
    wl_list_for_each(output, &snapshot->server->outputs, link) {
        if (strcmp(output->handle->name, info->name) != 0) continue;
        if (output->dpms_off && output->blank_state.valid) {
            snapshot->blanked[i] = true;
            struct setup_state *state = &snapshot->current[i];
            state->enabled = true;
            state->x = output->blank_state.x;
            state->y = output->blank_state.y;
            state->width = output->blank_state.width;
            state->height = output->blank_state.height;
            state->refresh = output->blank_state.refresh;
            state->scale = output->blank_state.scale;
            state->transform = output->blank_state.transform;
        }
        break;
    }
}

// Every connected output as the setup store sees it, identical monitors told apart by their connectors.
static void setups_take(struct server *server, struct setups_snapshot *snapshot) {
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->server = server;
    output_management_foreach(server->output_management, setups_visit, snapshot);
    const char *connectors[SETUPS_MAX_OUTPUTS];
    for (size_t i = 0; i < snapshot->count; i++) connectors[i] = snapshot->names[i];
    setup_disambiguate(snapshot->outputs, connectors, snapshot->count);
}

// The output set and lid state, to know whether a refused layout is being asked for again.
static void setups_signature(const struct setups_snapshot *snapshot, bool lid, char *out, size_t size) {
    size_t used = (size_t)snprintf(out, size, "lid=%d", lid ? 1 : 0);
    for (size_t i = 0; i < snapshot->count && used < size; i++) {
        used += (size_t)snprintf(out + used, size - used, ";%s", snapshot->outputs[i].id);
    }
}

static void setups_save(struct server *server) {
    char *text = setup_store_serialize(server->setups);
    if (text) {
        if (!mytop_config_write("output-setups", text)) {
            wlr_log(WLR_ERROR, "Could not store the display setups");
        }
        free(text);
    }
}

static void setups_remember(struct server *server) {
    if (!server->setups || server->locked) {
        wlr_log(WLR_INFO, "Not saving the display layout: %s", server->setups ? "the session is locked" : "no setup store");
        return;
    }
    struct setups_snapshot snapshot;
    setups_take(server, &snapshot);
    if (snapshot.count == 0) {
        wlr_log(WLR_INFO, "Not saving the display layout: no displays are reported");
        return;
    }
    setup_store_remember(server->setups, snapshot.outputs, snapshot.current, snapshot.count, lid_is_closed(server));
    setups_save(server);
    wlr_log(WLR_INFO, "Saved the display layout for %zu display(s)", snapshot.count);
}

// Sends what differs between `wanted` and now. 1 when applied, 0 when nothing differed, -1 when refused.
static int setups_apply(struct server *server, const struct setups_snapshot *snapshot,
        const struct setup_state *wanted, bool lid) {
    struct output_management_request requests[SETUPS_MAX_OUTPUTS];
    size_t count = 0;
    bool any_changed = false;
    for (size_t i = 0; i < snapshot->count; i++) {
        // A blanked display is left alone; it is on as far as the layout goes and gets it when it wakes.
        if (snapshot->blanked[i]) continue;
        const struct setup_state *have = &snapshot->current[i], *want = &wanted[i];
        // The lid policy decides whether the built-in panel is on.
        const bool keep_enable = snapshot->outputs[i].internal && lid;
        struct output_management_request request = {0};
        snprintf(request.name, sizeof(request.name), "%s", snapshot->names[i]);
        bool changed = false;
        if (!keep_enable && have->enabled != want->enabled) {
            request.has_enable = true;
            request.enable = want->enabled;
            changed = true;
        }
        const bool will_be_on = keep_enable ? have->enabled : want->enabled;
        if (will_be_on) {
            if (want->width != have->width || want->height != have->height || want->refresh != have->refresh) {
                request.has_mode = true;
                request.mode_width = want->width;
                request.mode_height = want->height;
                request.mode_refresh = want->refresh;
                changed = true;
            }
            // Every display that stays on gets its saved position, changed or not: a display wlroots placed
            // automatically at startup would otherwise be moved again when its neighbour gets a fixed position.
            request.has_position = true;
            request.x = want->x;
            request.y = want->y;
            if (want->x != have->x || want->y != have->y) changed = true;
            if (fabs(want->scale - have->scale) > 0.0005) {
                request.has_scale = true;
                request.scale = want->scale;
                changed = true;
            }
            if (want->transform != have->transform) {
                request.has_transform = true;
                request.transform = want->transform;
                changed = true;
            }
        }
        if (want->priority != have->priority) {
            request.has_priority = true;
            request.priority = (uint32_t)want->priority;
            changed = true;
        }
        requests[count++] = request;
        any_changed |= changed;
    }
    if (!any_changed) return 0;
    char reason[160] = "";
    server->setups_skip_remember = true;
    if (output_management_apply_requests(server->output_management, requests, count, reason, sizeof(reason))) {
        wlr_log(WLR_INFO, "Applied the saved display layout for these %zu display(s)", snapshot->count);
        return 1;
    }
    server->setups_skip_remember = false;
    wlr_log(WLR_ERROR, "The saved display layout could not be applied: %s", reason);
    return -1;
}

// Applies the saved setup for the displays now connected, when there is one.
static void setups_reconcile(struct server *server) {
    if (!server->setups) return;
    if (server->locked) {
        // The saved layout is the compositor's, not a client's, but it waits for the unlock all the same.
        server->setups_reconcile_pending = true;
        return;
    }
    struct setups_snapshot snapshot;
    setups_take(server, &snapshot);
    if (snapshot.count == 0) return;
    const bool lid = lid_is_closed(server);
    char signature[sizeof(server->setups_failed)];
    setups_signature(&snapshot, lid, signature, sizeof(signature));
    if (server->setups_failed[0] && strcmp(server->setups_failed, signature) == 0) return; // refused before
    server->setups_failed[0] = '\0';
    struct setup_state wanted[SETUPS_MAX_OUTPUTS];
    if (setup_store_query(server->setups, snapshot.outputs, snapshot.count, lid, wanted) != SETUP_SAVED) {
        return;
    }
    // The saved layout; if it is refused, the same without mode changes; then the current state stays.
    for (int attempt = 0; setup_restore_fallback(wanted, snapshot.current, snapshot.count, attempt); attempt++) {
        const int result = setups_apply(server, &snapshot, wanted, lid);
        if (result >= 0) {
            if (attempt > 0) wlr_log(WLR_INFO, "Applied the saved display layout without its modes");
            return;
        }
    }
    snprintf(server->setups_failed, sizeof(server->setups_failed), "%s", signature);
    wlr_log(WLR_ERROR, "The saved display layout for these displays was refused; keeping the current one until "
        "the connected displays change");
}

static void setups_idle_run(void *data) {
    struct server *server = data;
    server->setups_idle = NULL;
    const bool reconcile = server->setups_idle_reconcile;
    const bool remember = server->setups_idle_remember;
    server->setups_idle_reconcile = server->setups_idle_remember = false;
    if (reconcile) {
        setups_reconcile(server);
    }
    if (remember) {
        if (server->setups_skip_remember) {
            server->setups_skip_remember = false;
            wlr_log(WLR_INFO, "Not saving the display layout that was just restored");
        } else {
            setups_remember(server);
        }
    }
}

static void setups_schedule(struct server *server, bool reconcile, bool remember) {
    if (!server->setups || !server->display) {
        wlr_log(WLR_INFO, "Display layout %s was not scheduled: the store is not ready", remember ? "saving" : "restore");
        return;
    }
    server->setups_idle_reconcile |= reconcile;
    server->setups_idle_remember |= remember;
    if (!server->setups_idle) {
        server->setups_idle = wl_event_loop_add_idle(wl_display_get_event_loop(server->display),
            setups_idle_run, server);
    }
}

static void setups_load(struct server *server) {
    server->setups = setup_store_create();
    FILE *file = server->setups ? mytop_config_open("output-setups") : NULL;
    if (!file) return;
    char *text = calloc(1, 256 * 1024);
    if (text) {
        const size_t used = fread(text, 1, 256 * 1024 - 1, file);
        text[used] = 0;
        setup_store_parse(server->setups, text);
        free(text);
    }
    fclose(file);
}

static void output_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *output = wl_container_of(listener, output, destroy);
    close_tile_editor(output->server);
    if (output->server->custom_snap_output == output) {
        output->server->custom_snap_output = NULL;
        output->server->custom_snap_tile = -1;
    }
    if (output->portal_capture_count) {
        reset_portal_for_output_change(output->server);
    }
    cancel_layout_gestures(output->server);
    output_order_update(output->server->output_order, &output->order_entry,
        output->handle->name, false, false);
    wl_list_remove(&output->link);
    // Evaluate the grant before desktop recovery moves its window to another display.
    check_capture_output(output->server);
    struct layer *layer, *next;
    wl_list_for_each_safe(layer, next, &output->server->layer_surfaces, link) {
        if (layer->output == output) {
            wlr_layer_surface_v1_destroy(layer->handle);
        }
    }
    if (output->server->dpms) {
        dpms_output_gone(output->server->dpms, output);
    }
    wl_list_remove(&output->frame.link);
    wl_list_remove(&output->present.link);
    wl_list_remove(&output->request_state.link);
    wl_list_remove(&output->destroy.link);
    apply_lid_policy(output->server);
    setups_schedule(output->server, true, false);
    arrange_layers(output->server);
    recover_floating_windows(output->server);
    sync_taskbar_windows(output->server);
    arrange_lock_surfaces(output->server);
    acknowledge_lock(output->server);
    free(output);
}

// Scale for a display with no saved setting: the --output-scale option when
// given, otherwise the density of the panel (see mytop_recommended_scale).
static float default_scale_for(const struct server *server, struct wlr_output *output) {
    if (server->output_scale_explicit) {
        return server->output_scale;
    }
    const struct wlr_output_mode *mode = wlr_output_preferred_mode(output);
    if (!mode) {
        return server->output_scale;
    }
    return mytop_recommended_scale(output->phys_width, output->phys_height, mode->width, mode->height,
        output_is_internal_panel(output));
}

static bool commit_output_configuration(struct wlr_output *output, bool enabled, float default_scale,
        const struct output_settings *settings, struct wlr_output_mode *mode) {
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, enabled);
    if (enabled) {
        wlr_output_state_set_scale(&state, settings && settings->scale ? settings->scale : default_scale);
        if (settings && settings->has_transform) {
            wlr_output_state_set_transform(&state, settings->transform);
        } else if (!settings && output->transform != WL_OUTPUT_TRANSFORM_NORMAL) {
            // A fallback may re-enable an output with its previous rotation.
            wlr_output_state_set_transform(&state, WL_OUTPUT_TRANSFORM_NORMAL);
        }
        if (mode) {
            wlr_output_state_set_mode(&state, mode);
        }
    }
    bool committed = wlr_output_commit_state(output, &state);
    wlr_output_state_finish(&state);
    return committed;
}

static bool configure_output(struct wlr_output *output, bool enabled, float default_scale,
        const struct output_settings *settings) {
    struct wlr_output_mode *preferred = enabled ? wlr_output_preferred_mode(output) : NULL;
    struct wlr_output_mode *closest = NULL;
    if (enabled && settings && settings->mode_width) {
        struct wlr_output_mode *mode;
        // Keep the requested resolution when its exact refresh is unavailable.
        long long closest_delta = LLONG_MAX;
        wl_list_for_each(mode, &output->modes, link) {
            if (mode->width != settings->mode_width || mode->height != settings->mode_height) {
                continue;
            }
            long long delta = llabs((long long)mode->refresh - settings->mode_refresh);
            if (delta < closest_delta) {
                closest = mode;
                closest_delta = delta;
            }
        }
        if (closest && commit_output_configuration(output, true, default_scale, settings, closest)) {
            if (closest_delta) {
                wlr_log(WLR_INFO, "Using %dx%d@%d mHz on %s (requested %d mHz)",
                    closest->width, closest->height, closest->refresh, output->name, settings->mode_refresh);
            }
            return true;
        }
        wlr_log(WLR_ERROR, "Could not apply the configured mode %dx%d@%d mHz on %s",
            settings->mode_width, settings->mode_height, settings->mode_refresh, output->name);
        wl_list_for_each(mode, &output->modes, link) {
            if (mode->width == settings->mode_width && mode->height == settings->mode_height) {
                wlr_log(WLR_INFO, "%s advertises mode=%dx%d@%d",
                    output->name, mode->width, mode->height, mode->refresh);
            }
        }
    }
    if (enabled && settings && (settings->scale || settings->has_transform)) {
        if ((!closest || preferred != closest)
                && commit_output_configuration(output, true, default_scale, settings, preferred)) {
            return true;
        }
        wlr_log(WLR_ERROR, "Could not apply the configured scale and rotation to %s, trying defaults", output->name);
        if (closest && closest != preferred
                && commit_output_configuration(output, true, default_scale, NULL, closest)) {
            wlr_log(WLR_INFO, "Keeping %dx%d@%d mHz on %s with default scale and rotation",
                closest->width, closest->height, closest->refresh, output->name);
            return true;
        }
    }
    return commit_output_configuration(output, enabled, default_scale, NULL, preferred);
}

struct unmanaged_output {
    struct server *server;
    struct wlr_output *handle;
    bool enabled;
    struct wl_listener commit, destroy;
};

static void unmanaged_output_committed(struct wl_listener *listener, void *data) {
    (void)data;
    struct unmanaged_output *output = wl_container_of(listener, output, commit);
    if (output->enabled == output->handle->enabled) {
        return;
    }
    output->enabled = output->handle->enabled;
    if (output->enabled) {
        ++output->server->unmanaged_enabled_outputs;
    } else {
        --output->server->unmanaged_enabled_outputs;
        acknowledge_lock(output->server);
    }
}

static void unmanaged_output_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct unmanaged_output *output = wl_container_of(listener, output, destroy);
    struct server *server = output->server;
    wl_list_remove(&output->commit.link);
    wl_list_remove(&output->destroy.link);
    if (output->enabled) {
        --server->unmanaged_enabled_outputs;
        acknowledge_lock(server);
    }
    free(output);
}

static void remember_unmanaged_output(struct server *server, struct wlr_output *handle) {
    struct unmanaged_output *output = calloc(1, sizeof(*output));
    if (!output) {
        // Remain fail-closed when we cannot track the lifetime of this output.
        server->untracked_output = true;
        return;
    }
    output->server = server;
    output->handle = handle;
    output->enabled = handle->enabled;
    if (output->enabled) {
        ++server->unmanaged_enabled_outputs;
    }
    listen_wayland(&handle->events.commit, &output->commit, unmanaged_output_committed);
    listen_wayland(&handle->events.destroy, &output->destroy, unmanaged_output_destroyed);
}

// Puts an initialised and configured output into the layout and the scene.
// Takes ownership of `output`, and leaves the connector unmanaged on failure.
static void attach_output(struct server *server, struct output *output, struct wlr_output *handle,
        const struct output_settings *settings, bool explicit_position, int x, int y) {
    struct wlr_scene_output *view = wlr_scene_output_create(server->scene, handle);
    if (view) {
        // Observe output destruction before the layout removes its Wayland resources.
        workspace_server_add_output(server->workspaces, handle);
    }
    struct wlr_output_layout_output *layout_output = NULL;
    if (view) {
        if (explicit_position) {
            layout_output = wlr_output_layout_add(server->layout, handle, x, y);
        } else if (settings) {
            layout_output = wlr_output_layout_add(server->layout, handle, settings->x, settings->y);
        } else {
            layout_output = wlr_output_layout_add_auto(server->layout, handle);
        }
    }
    if (!layout_output) {
        if (view) {
            wlr_scene_output_destroy(view);
        }
        // An output that was already disabled during lock cannot show desktop
        // content. Only attempt another commit if startup actually enabled it.
        if (handle->enabled) {
            configure_output(handle, false, server->output_scale, NULL);
        }
        remember_unmanaged_output(server, handle);
        free(output);
        wlr_log(WLR_ERROR, "Could not attach %s to the scene", handle->name);
        return;
    }
    wlr_scene_output_layout_add_output(server->scene_layout, layout_output, view);
    output->server = server;
    output->handle = handle;
    output->deferred_enable = server->locked;
    output->order_entry.priority = settings ? settings->priority : 0;
    wl_list_insert(server->outputs.prev, &output->link);
    listen_wayland(&handle->events.frame, &output->frame, output_frame);
    listen_wayland(&handle->events.present, &output->present, output_present);
    listen_wayland(&handle->events.request_state, &output->request_state, output_request_state);
    listen_wayland(&handle->events.destroy, &output->destroy, output_destroy);
    output_order_update(server->output_order, &output->order_entry,
        handle->name, handle->global != NULL, handle->enabled);
    output_management_output_changed(server->output_management, handle);
    arrange_layers(server);
    recover_floating_windows(server);
    arrange_lock_surfaces(server);
    sync_taskbar_windows(server);
    if (server->locked) {
        wlr_output_schedule_frame(handle);
    } else if (handle->enabled) {
        log_output_configuration(server, handle);
    }
}


static void start_output(struct server *server, struct wlr_output *handle,
        const struct output_settings *settings) {
    struct output *output = calloc(1, sizeof(*output));
    if (!output || !wlr_output_init_render(handle, server->allocator, server->renderer)) {
        remember_unmanaged_output(server, handle);
        free(output);
        wlr_log(WLR_ERROR, "Could not initialize %s", handle->name);
        return;
    }
    if (!configure_output(handle, !server->locked, default_scale_for(server, handle), settings)) {
        remember_unmanaged_output(server, handle);
        free(output);
        wlr_log(WLR_ERROR, "Could not enable %s", handle->name);
        return;
    }
    // The hosted primary belongs at the origin. Auto placement would move
    // it when a second explicitly positioned headless output appears.
    attach_output(server, output, handle, settings, server->hosted_headless, 0, 0);
}

static void new_output(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_output);
    struct wlr_output *handle = data;
    output_management_add_output(server->output_management, handle);
    // A newly requested virtual connector starts disabled. Only the shared
    // arrangement transaction may enable and advertise it to clients.
    if (server->host_creating_output) return;
    const struct output_settings *settings = output_config_lookup(server->output_config, handle->name);
    if (settings && settings->disabled) {
        if (handle->enabled && !configure_output(handle, false, server->output_scale, NULL)) {
            remember_unmanaged_output(server, handle);
            wlr_log(WLR_ERROR, "Could not disable %s as configured", handle->name);
        } else {
            wlr_log(WLR_INFO, "Leaving %s disabled as configured", handle->name);
        }
        return;
    }
    start_output(server, handle, settings);
    apply_lid_policy(server);
    setups_schedule(server, true, false);
    apply_auto_rotation(server);
}

// Only the private desktop shell connection may read or change the display
// arrangement. Every other client, including guests and capture clients, sees
// neither global.

// The authenticated host owns the virtual desktop's presentation geometry.
// Real connector discovery and the KDE/Lavender display API are unchanged.
#define HOST_OUTPUT_MAX 4
#define HOST_OUTPUT_PIXELS_MAX (16LL * 1024 * 1024)

static bool host_output_admitted(struct server *server, struct wl_client *client) {
    return server->hosted_headless && !server->locked &&
        headless_host_is_client(server->headless_host, client);
}

static bool host_output_geometry_valid(struct server *server, const struct wlr_output *current,
        int32_t width, int32_t height, int32_t x, int32_t y, uint32_t scale, uint32_t transform) {
    if (width < 64 || width > 4096 || height < 64 || height > 4096 ||
            x < -16384 || x > 16384 || y < -16384 || y > 16384 ||
            scale < 30 || scale > 480 || transform > WL_OUTPUT_TRANSFORM_FLIPPED_270) return false;
    int64_t pixels = (int64_t)width * height;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->handle != current && output->handle->enabled)
            pixels += (int64_t)output->handle->width * output->handle->height;
    }
    return pixels <= HOST_OUTPUT_PIXELS_MAX;
}

static bool host_output_configure(struct server *server, struct wlr_output *output,
        int32_t width, int32_t height, int32_t x, int32_t y, uint32_t scale, uint32_t transform,
        char *reason, size_t reason_size) {
    struct output_management_request request = {
        .has_enable = true, .enable = true,
        .has_mode = true, .custom_mode = true, .mode_width = width, .mode_height = height, .mode_refresh = 60000,
        .has_position = true, .x = x, .y = y, .has_scale = true, .scale = (double)scale / 120.0,
        .has_transform = true, .transform = (int32_t)transform,
    };
    snprintf(request.name, sizeof(request.name), "%s", output->name);
    return output_management_apply_requests(server->output_management, &request, 1, reason, reason_size);
}

static struct wlr_output *host_output_from_resource(struct server *server, struct wl_resource *resource) {
    struct wlr_output *output = wlr_output_from_resource(resource);
    return output && wlr_output_is_headless(output) && output_for(server, output) ? output : NULL;
}

static void host_outputs_create(struct wl_client *client, struct wl_resource *resource, uint32_t serial,
        int32_t width, int32_t height, int32_t x, int32_t y, uint32_t scale, uint32_t transform) {
    struct server *server = wl_resource_get_user_data(resource);
    char reason[160] = "";
    char name[64] = "";
    bool success = false;
    if (!host_output_admitted(server, client)) {
        snprintf(reason, sizeof(reason), "Host output control is unavailable");
    } else if (wl_list_length(&server->outputs) >= HOST_OUTPUT_MAX ||
            !host_output_geometry_valid(server, NULL, width, height, x, y, scale, transform)) {
        snprintf(reason, sizeof(reason), "Virtual display limit or invalid geometry");
    } else {
        server->host_creating_output = true;
        struct wlr_output *output = wlr_headless_add_output(server->headless_backend, width, height);
        server->host_creating_output = false;
        if (output) {
            success = host_output_configure(server, output, width, height, x, y, scale, transform,
                reason, sizeof(reason));
            if (success) snprintf(name, sizeof(name), "%s", output->name);
            else wlr_output_destroy(output);
        } else {
            snprintf(reason, sizeof(reason), "Could not create a virtual display");
        }
    }
    mytop_host_outputs_v1_send_result(resource, serial, success, name, reason);
}

static void host_outputs_configure(struct wl_client *client, struct wl_resource *resource, uint32_t serial,
        struct wl_resource *output_resource, int32_t width, int32_t height, int32_t x, int32_t y,
        uint32_t scale, uint32_t transform) {
    struct server *server = wl_resource_get_user_data(resource);
    struct wlr_output *output = host_output_from_resource(server, output_resource);
    char reason[160] = "";
    bool success = false;
    if (!host_output_admitted(server, client) || !output) {
        snprintf(reason, sizeof(reason), "Host output is unavailable");
    } else if (!host_output_geometry_valid(server, output, width, height, x, y, scale, transform)) {
        snprintf(reason, sizeof(reason), "Invalid virtual display geometry");
    } else {
        success = host_output_configure(server, output, width, height, x, y, scale, transform,
            reason, sizeof(reason));
    }
    mytop_host_outputs_v1_send_result(resource, serial, success, output ? output->name : "", reason);
}

static void host_outputs_remove(struct wl_client *client, struct wl_resource *resource, uint32_t serial,
        struct wl_resource *output_resource) {
    struct server *server = wl_resource_get_user_data(resource);
    struct wlr_output *output = host_output_from_resource(server, output_resource);
    char reason[160] = "", name[64] = "";
    bool success = false;
    if (!host_output_admitted(server, client) || !output) {
        snprintf(reason, sizeof(reason), "Host output is unavailable");
    } else {
        struct output_management_request request = {.has_enable = true, .enable = false};
        snprintf(request.name, sizeof(request.name), "%s", output->name);
        snprintf(name, sizeof(name), "%s", output->name);
        // The shared arrangement operation refuses to disable the final output.
        success = output_management_apply_requests(server->output_management, &request, 1, reason, sizeof(reason));
        if (success) wlr_output_destroy(output);
    }
    mytop_host_outputs_v1_send_result(resource, serial, success, name, reason);
}

static void host_outputs_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct mytop_host_outputs_v1_interface host_outputs_impl = {
    .destroy = host_outputs_destroy,
    .create = host_outputs_create,
    .configure = host_outputs_configure,
    .remove = host_outputs_remove,
};

static void bind_host_outputs(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct server *server = data;
    struct wl_resource *resource = wl_resource_create(client, &mytop_host_outputs_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    if (!host_output_admitted(server, client)) {
        wl_resource_post_error(resource, 0, "Private host output control required");
        return;
    }
    wl_resource_set_implementation(resource, &host_outputs_impl, server, NULL);
}

static enum output_management_tier output_management_tier_of(void *data, const struct wl_client *client) {
    const struct server *server = data;
    if (server->panel_client && client == server->panel_client) {
        return OUTPUT_MANAGEMENT_WRITE;
    }
    // The settings app the compositor started itself, over its own private
    // connection, so the display page can change the arrangement. Nobody else
    // gets it: a settings window opened any other way sees no displays.
    if (server->settings_client && client == server->settings_client && !server->locked) {
        return OUTPUT_MANAGEMENT_WRITE;
    }
    return OUTPUT_MANAGEMENT_NONE;
}

// Audit item G2: key grabs for the session's global shortcut host. Only the
// private shell connection (and the helper it passes the socket to) may bind.
static struct wl_client *private_shell_client(void *data) {
    const struct server *server = data;
    return server->private_desktop_session ? server->panel_client : NULL;
}

static bool effects_locked(void *data) {
    const struct server *server = data;
    return server->locked;
}

static bool global_shortcuts_locked(void *data) {
    const struct server *server = data;
    return server->locked;
}

static bool output_management_busy(void *data) {
    const struct server *server = data;
    return server->locked;
}

static int output_management_get_priority(void *data, struct wlr_output *handle) {
    struct server *server = data;
    const struct output *output = output_for(server, handle);
    return output ? output->order_entry.priority : 0;
}

static void output_management_set_priority(void *data, struct wlr_output *handle, int priority) {
    struct server *server = data;
    struct output *output = output_for(server, handle);
    if (output) {
        output_order_set_priority(server->output_order, &output->order_entry, priority);
    }
}

static bool output_management_prepare_enable(void *data, struct wlr_output *handle) {
    struct server *server = data;
    return handle->renderer || wlr_output_init_render(handle, server->allocator, server->renderer);
}

static bool output_management_attach(void *data, struct wlr_output *handle, int x, int y) {
    struct server *server = data;
    struct output *output = output_for(server, handle);
    if (output) {
        struct wlr_scene_output *view = wlr_scene_get_scene_output(server->scene, handle);
        struct wlr_output_layout_output *layout_output = view ? wlr_output_layout_add(server->layout, handle, x, y) : NULL;
        if (!layout_output) {
            return false;
        }
        wlr_scene_output_layout_add_output(server->scene_layout, layout_output, view);
        return true;
    }
    output = calloc(1, sizeof(*output));
    if (!output) {
        return false;
    }
    // On failure this leaves the connector unmanaged, so report whether it is attached.
    attach_output(server, output, handle, NULL, true, x, y);
    return output_for(server, handle) != NULL;
}

static void output_management_detach(void *data, struct wlr_output *handle) {
    struct server *server = data;
    wlr_output_layout_remove(server->layout, handle);
}

static void output_management_applied(void *data, struct wlr_output *handle) {
    struct server *server = data;
    struct output *output = output_for(server, handle);
    if (output) {
        output_arrangement_applied(output);
    }
    kwin_facade_displays_changed(server->kwin_facade);
    wlr_log(WLR_INFO, "Display change applied on %s", handle->name);
    setups_schedule(server, false, true);
}

static uint32_t switching_key_bit(uint32_t keycode);

static void keyboard_enter(struct server *server, struct wlr_surface *surface) {
    if (server->locked && !wlr_session_lock_surface_v1_try_from_wlr_surface(surface)) {
        return;
    }
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
    if (keyboard) {
        uint32_t swallowed = 0;
        const struct device *owner = NULL;
        struct device *device;
        wl_list_for_each(device, &server->devices, link) {
            if (device->handle == &keyboard->base) {
                swallowed = device->swallowed_shortcuts;
                owner = device;
                break;
            }
        }
        uint32_t keycodes[WLR_KEYBOARD_KEYS_CAP];
        size_t count = 0;
        for (size_t i = 0; i < keyboard->num_keycodes; i++) {
            const uint32_t code = keyboard->keycodes[i];
            // Keys the overview or the switching shortcuts took stay with the compositor (piece C).
            if (owner && ((code < 256 && (owner->overview_keys[code / 8] & (1u << (code % 8))))
                    || (owner->switching_swallowed & switching_key_bit(code)))) {
                continue;
            }
            if (!(swallowed & shortcut_for_key(code))) {
                keycodes[count++] = code;
            }
        }
        wlr_seat_keyboard_notify_enter(server->seat, surface,
            keycodes, count, &keyboard->modifiers);
    }
}

static struct layer *exclusive_layer(struct server *server) {
    for (int z = OVERLAY; z >= TOP; z--) {
        struct layer *layer;
        wl_list_for_each(layer, &server->layer_surfaces, link) {
            if (layer->output->handle->enabled && layer->handle->surface->mapped && (int)layer_of(layer) == z
                    && layer->handle->current.keyboard_interactive
                        == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
                return layer;
            }
        }
    }
    return NULL;
}

static void focus_layer(struct server *server, struct layer *layer) {
    cancel_switcher(server);
    server->focused_layer = layer;
    keyboard_enter(server, layer->handle->surface);
}

// Whether the window is on the desktop being shown (KWin's Window::isOnCurrentDesktop).
static bool window_on_current_desktop(const struct window *window) {
    return window_desktops_contains(window->desktops, window->server->workspace);
}

// The one desktop that stands for the window where only one fits (the switcher, the overview, session restore,
// activation): its last desktop, or the current one when it is on all of them (Window::desktops().constLast()).
static unsigned window_desktop(const struct window *window) {
    return window_desktops_last(window->desktops, window->server->workspace);
}

static struct window *next_workspace_window(struct server *server, struct wl_list *after) {
    for (struct wl_list *link = after->next; link != &server->mapped_windows; link = link->next) {
        struct window *window = wl_container_of(link, window, mapped_link);
        if (window_on_current_desktop(window) && !window->minimized) {
            return window;
        }
    }
    return NULL;
}

static void raise_fullscreen(struct server *server, struct window *window) {
    if (server->front_fullscreen == window) {
        return;
    }
    if (server->front_fullscreen) {
        wlr_scene_node_reparent(&server->front_fullscreen->tree->node, server->layers[WINDOWS]);
    }
    server->front_fullscreen = window;
    if (window) {
        wlr_scene_node_reparent(&window->tree->node, server->layers[FULLSCREEN]);
    }
}

static void set_window_activated(struct window *window, bool activated) {
    window->ops->set_activated(window, activated);
    if (window->surface && window->surface->mapped) {
        effects_scene_window_activated(window->server->effects, window->tree, window_layout_box(window),
            activated, true);
    }
    if (window->task) {
        wlr_foreign_toplevel_handle_v1_set_activated(window->task, activated);
    }
}

// Keep above and keep below (piece E of tracker #1017): after anything is raised, windows kept below go to the
// bottom of the window layer and windows kept above go to its top, each group in the order last focused.
static void restack_kept_windows(struct server *server) {
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window->keep_below && !window->keep_above) {
            wlr_scene_node_lower_to_bottom(&window->tree->node);
        }
    }
    wl_list_for_each_reverse(window, &server->mapped_windows, mapped_link) {
        if (window->keep_above) {
            wlr_scene_node_raise_to_top(&window->tree->node);
        }
    }
}

static void raise_window(struct window *window) {
    wlr_scene_node_raise_to_top(&window->tree->node);
    restack_kept_windows(window->server);
}

static void lower_window(struct window *window) {
    wlr_scene_node_lower_to_bottom(&window->tree->node);
    restack_kept_windows(window->server);
}

// Workspace::raiseOrLowerWindow: a window already on top of its own group is lowered, any other is raised.
static bool window_on_top(const struct window *window) {
    const struct wlr_scene_node *node = &window->tree->node;
    for (const struct wl_list *link = node->link.next; link != &node->parent->children; link = link->next) {
        const struct wlr_scene_node *above = wl_container_of(link, above, link);
        const struct focus_target *target = above->data;
        if (!above->enabled || !target || !target->window || target->window->tree != above) continue;
        if (window->keep_above || !target->window->keep_above) return false;
    }
    return true;
}

static void set_window_keep_above(struct window *window, bool above) {
    window->keep_above = above;
    if (above) window->keep_below = false;
    restack_kept_windows(window->server);
    sync_decoration(window);
}

static void set_window_keep_below(struct window *window, bool below) {
    window->keep_below = below;
    if (below) window->keep_above = false;
    if (below) {
        lower_window(window);
    } else {
        restack_kept_windows(window->server);
    }
    sync_decoration(window);
}

static void focus_window(struct server *server, struct window *window) {
    cancel_switcher(server);
    struct window *previous = next_workspace_window(server, &server->mapped_windows);
    if (previous && previous != window) {
        set_window_activated(previous, false);
    }
    set_window_activated(window, true);
    raise_fullscreen(server, window->fullscreen ? window : NULL);
    if (!server->focus_without_raise) {
        wlr_scene_node_raise_to_top(&window->tree->node);
        restack_kept_windows(server);
    }
    wl_list_remove(&window->mapped_link);
    wl_list_insert(&server->mapped_windows, &window->mapped_link);
    struct layer *exclusive = exclusive_layer(server);
    if (exclusive) {
        focus_layer(server, exclusive);
    } else {
        if (server->focused_layer) {
            wlr_seat_keyboard_end_grab(server->seat);
        }
        server->focused_layer = NULL;
        keyboard_enter(server, window->surface);
    }
}

static void restore_focus(struct server *server) {
    if (server->locked) {
        return;
    }
    struct layer *exclusive = exclusive_layer(server);
    if (exclusive) {
        focus_layer(server, exclusive);
    } else {
        struct window *next = next_workspace_window(server, &server->mapped_windows);
        if (next) {
            focus_window(server, next);
        } else {
            server->focused_layer = NULL;
            wlr_seat_keyboard_notify_clear_focus(server->seat);
        }
    }
}

static bool window_visible(const struct window *window) {
    return window_on_current_desktop(window) && !window->minimized;
}

static struct window *keyboard_focused_window(struct server *server) {
    struct wlr_surface *focus = server->seat->keyboard_state.focused_surface;
    if (!focus) return NULL;
    struct wlr_surface *root = wlr_surface_get_root_surface(focus);
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window_visible(window) && window->surface == root) return window;
    }
    return NULL;
}

static struct wlr_output *launcher_output(struct server *server) {
    if (server->focused_layer) {
        struct wlr_output *layer_output = server->focused_layer->handle->output;
        if (layer_output && layer_output->enabled) return layer_output;
    }
    struct wlr_output *pointer_output = wlr_output_layout_output_at(
        server->layout, server->cursor->x, server->cursor->y);
    struct window *focused = keyboard_focused_window(server);
    if (!focused) return pointer_output;

    const struct wlr_box geometry = window_display_geometry(focused);
    struct wlr_output *best = pointer_output;
    int64_t best_area = 0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        const int64_t area = box_output_overlap(geometry, output);
        if (area > best_area || (area > 0 && area == best_area && output->handle == pointer_output)) {
            best = output->handle;
            best_area = area;
        }
    }
    return best;
}

// The trusted prompt on screen (tracker issue 1004, step 2c). It sits on its own layer above everything but the
// lock screen, with the rest dimmed. While it is up, keys from real keyboards and presses from the real pointer and
// touch screens go to it and nowhere else. Windowcast's remote keyboard and pointer inject into the seat directly,
// not through these devices, so they never reach it.
static uint64_t prompt_clock_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

static bool prompt_up(const struct server *server) {
    return server->prompt_surface != NULL;
}

static bool prompt_pass_pointer(struct wlr_scene_buffer *buffer, double *x, double *y) {
    (void)buffer;
    (void)x;
    (void)y;
    return false;
}

static void prompt_hide(struct server *server) {
    if (!prompt_up(server)) return;
    wlr_scene_node_destroy(&server->prompt_surface->node);
    server->prompt_surface = NULL;
    if (server->prompt_dim) {
        wlr_scene_node_destroy(&server->prompt_dim->node);
        server->prompt_dim = NULL;
    }
    if (server->prompt_timer) wl_event_source_timer_update(server->prompt_timer, 0);
    restore_focus(server);
}

static void prompt_refresh(struct server *server) {
    const uint64_t now = prompt_clock_ms();
    const struct prompt_request *request = trusted_prompt_current(server->prompt);
    if (!request || server->locked) {
        if (request) trusted_prompt_refuse_all(server->prompt);
        prompt_hide(server);
        return;
    }
    struct wlr_output *output = launcher_output(server);
    struct wlr_box box = {0};
    if (output && output->enabled) wlr_output_layout_get_box(server->layout, output, &box);
    const int width = box.width - 32 > 480 ? 480 : box.width - 32;
    if (!output || !output->enabled
            || !trusted_prompt_layout(trusted_prompt_button_count(server->prompt), width, &server->prompt_layout)
            || box.height < server->prompt_layout.height + 32) {
        // Nowhere to ask: refuse rather than let the call through unasked.
        wlr_log(WLR_ERROR, "Trusted prompt: no output can show it, refusing");
        trusted_prompt_refuse_all(server->prompt);
        prompt_hide(server);
        return;
    }
    const double scale = output->scale > 3 ? 3 : output->scale < 1 ? 1 : output->scale;
    struct wlr_buffer *pixels = trusted_prompt_render(server->prompt, &server->prompt_layout, now, scale);
    if (!pixels) {
        trusted_prompt_refuse_all(server->prompt);
        prompt_hide(server);
        return;
    }
    const bool first = !prompt_up(server);
    if (first) {
        // Nothing a client started may carry on underneath: grabs, the switcher and touches end, focus leaves. A
        // screenshot pick is cancelled: the prompt needs the screen and the seat.
        shot_pick_abort(server);
        cancel_switcher(server);
        cancel_touches(server);
        finish_window_grab(server);
        wlr_seat_pointer_end_grab(server->seat);
        wlr_seat_keyboard_end_grab(server->seat);
        wlr_seat_pointer_notify_clear_focus(server->seat);
        wlr_seat_keyboard_notify_clear_focus(server->seat);
        struct wlr_box all;
        wlr_output_layout_get_box(server->layout, NULL, &all);
        const float dim[4] = {0, 0, 0, 0.55f};
        server->prompt_dim = wlr_scene_rect_create(server->layers[TRUSTED_PROMPT], all.width, all.height, dim);
        if (server->prompt_dim) wlr_scene_node_set_position(&server->prompt_dim->node, all.x, all.y);
        server->prompt_surface = wlr_scene_buffer_create(server->layers[TRUSTED_PROMPT], pixels);
        if (server->prompt_surface) server->prompt_surface->point_accepts_input = prompt_pass_pointer;
        if (!server->prompt_timer) {
            server->prompt_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
                prompt_timer_tick, server);
        }
    } else {
        wlr_scene_buffer_set_buffer(server->prompt_surface, pixels);
    }
    wlr_buffer_drop(pixels);
    if (!server->prompt_surface) {
        if (server->prompt_dim) {
            wlr_scene_node_destroy(&server->prompt_dim->node);
            server->prompt_dim = NULL;
        }
        trusted_prompt_refuse_all(server->prompt);
        return;
    }
    wlr_scene_buffer_set_dest_size(server->prompt_surface, server->prompt_layout.width, server->prompt_layout.height);
    server->prompt_box = (struct wlr_box){box.x + (box.width - server->prompt_layout.width) / 2,
        box.y + (box.height - server->prompt_layout.height) / 2, server->prompt_layout.width,
        server->prompt_layout.height};
    wlr_scene_node_set_position(&server->prompt_surface->node, server->prompt_box.x, server->prompt_box.y);
    // Redraw once a second for the countdown; the tick refuses when the time is up.
    if (server->prompt_timer) wl_event_source_timer_update(server->prompt_timer, 1000);
}

static int prompt_timer_tick(void *data) {
    struct server *server = data;
    trusted_prompt_tick(server->prompt, prompt_clock_ms());
    prompt_refresh(server);
    return 0;
}

static void prompt_choose(struct server *server, enum prompt_button button) {
    const struct prompt_request *request = trusted_prompt_current(server->prompt);
    if (request) {
        char who[320];
        caller_identity_describe(&request->caller, who, sizeof(who));
        wlr_log(WLR_INFO, "Trusted prompt: %s for %s (%s)", button == PROMPT_DENY ? "denied"
            : button == PROMPT_ALLOW_ALWAYS ? "allowed always" : "allowed once", who,
            trusted_prompt_call_text(request->call));
    }
    trusted_prompt_answer(server->prompt, button, prompt_clock_ms());
    if (button == PROMPT_ALLOW_ALWAYS && server->caller_rules_path[0]
            && !caller_rules_save(server->caller_rules, server->caller_rules_path)) {
        wlr_log(WLR_ERROR, "Trusted prompt: could not save the allow rules to %s", server->caller_rules_path);
    }
    prompt_refresh(server);
}

static bool prompt_key(struct server *server, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    if (!prompt_up(server)) return false;
    if (event->state != WL_KEYBOARD_KEY_STATE_PRESSED) return true;
    const xkb_keysym_t sym = xkb_state_key_get_one_sym(keyboard->xkb_state, event->keycode + 8);
    const bool shift = wlr_keyboard_get_modifiers(keyboard) & WLR_MODIFIER_SHIFT;
    switch (sym) {
    case XKB_KEY_Tab:
        trusted_prompt_move_focus(server->prompt, shift ? -1 : 1);
        break;
    case XKB_KEY_ISO_Left_Tab:
    case XKB_KEY_Left:
        trusted_prompt_move_focus(server->prompt, -1);
        break;
    case XKB_KEY_Right:
        trusted_prompt_move_focus(server->prompt, 1);
        break;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
    case XKB_KEY_space:
        prompt_choose(server, trusted_prompt_button(server->prompt, trusted_prompt_focus(server->prompt)));
        return true;
    case XKB_KEY_Escape:
        prompt_choose(server, PROMPT_DENY);
        return true;
    default:
        return true;
    }
    prompt_refresh(server);
    return true;
}

static void prompt_press(struct server *server, double lx, double ly) {
    if (!prompt_up(server)) return;
    const int hit = trusted_prompt_hit(&server->prompt_layout, lx - server->prompt_box.x, ly - server->prompt_box.y);
    if (hit >= 0) prompt_choose(server, trusted_prompt_button(server->prompt, (size_t)hit));
}

// Hands a question to the prompt. Refused at once while locked, as the rules say.
static void prompt_ask(struct server *server, const struct prompt_request *request) {
    if (server->locked || !server->prompt) {
        if (request->done) request->done(request->token, false);
        return;
    }
    trusted_prompt_submit(server->prompt, request, prompt_clock_ms());
    prompt_refresh(server);
}

static void update_window_suspension(struct window *window) {
    struct server *server = window->server;
    bool suspended = server->locked || !window_visible(window);
    struct window_share *share = share_for_window(server, window);
    if (suspended && share) {
        stop_capture(share);
    }
    if (window->ops->set_suspended) {
        window->ops->set_suspended(window, suspended);
    }
    sync_taskbar_window(window);
}

static void finish_window_grab(struct server *server) {
    hide_snap_preview(server);
    struct window *window = server->grabbed_window;
    if (window && window->handle && server->resize_edges && window->surface->mapped) {
        window->resize_final_serial = wlr_xdg_toplevel_set_resizing(window->handle, false);
        window->resize_ending = true;
    }
    const bool moved = window && !server->menu_grab;
    server->grabbed_window = NULL;
    server->resize_edges = WLR_EDGE_NONE;
    server->menu_grab = false;
#if WLR_HAS_XWAYLAND
    server->xwayland_press_window = NULL;
#endif
    if (moved && window->surface->mapped && !server->locked) {
        // A move or resize ended (Rules::update for Position and Size): Remember settings take the new place, and a
        // forced position or screen holds, so the window goes back to it (tracker #1040, item 02).
        remember_window_rules(window, false);
        apply_window_rules(window, false);
    }
}

static void minimize_window(struct window *window) {
    struct server *server = window->server;
    cancel_switcher_for_window(window);
    if (server->locked || !window_visible(window) || !window->surface->mapped) {
        return;
    }
    bool was_focused = next_workspace_window(server, &server->mapped_windows) == window;
    if (server->grabbed_window == window) {
        finish_window_grab(server);
    }
    if (server->front_fullscreen == window) {
        raise_fullscreen(server, NULL);
    }
    cancel_window_touches(window);
    window->minimized = true;
    if (window->ops->set_minimized) {
        window->ops->set_minimized(window, true);
    }
    wl_list_remove(&window->mapped_link);
    wl_list_insert(&server->mapped_windows, &window->mapped_link);
    effects_scene_window_minimizing(server->effects, window->tree, window_layout_box(window), NULL);
    wlr_scene_node_set_enabled(&window->tree->node, false);
    set_window_activated(window, false);
    update_window_suspension(window);
    update_idle_inhibition(server);
    struct wlr_surface *pointer = server->seat->pointer_state.focused_surface;
    if (popup_root_surface(pointer) == window->surface) {
        wlr_seat_pointer_end_grab(server->seat);
        wlr_seat_pointer_clear_focus(server->seat);
    }
    if (was_focused && !server->focused_layer) {
        wlr_seat_keyboard_end_grab(server->seat);
        restore_focus(server);
    }
}

static void restore_window(struct window *window) {
    if (window->minimized) {
        window->minimized = false;
        if (window->ops->set_minimized) {
            window->ops->set_minimized(window, false);
        }
        wlr_scene_node_set_enabled(&window->tree->node, true);
        if (window_visible(window)) {
            effects_scene_window_restored(window->server->effects, window->tree, window_layout_box(window), NULL);
        }
        update_window_suspension(window);
    }
}

static void restore_minimized_window(struct server *server) {
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window_on_current_desktop(window) && window->minimized) {
            restore_window(window);
            focus_window(server, window);
            return;
        }
    }
}

static void revoke_activation_tokens(struct server *server) {
    struct wlr_xdg_activation_token_v1 *token;
    wl_list_for_each(token, &server->activation->tokens, link) {
        token->data = NULL;
    }
}

static bool panel_owns_on_demand_focus(const struct server *server) {
    const struct layer *focused = server->focused_layer;
    return focused && server->panel_client &&
        focused->handle->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND &&
        wl_resource_get_client(focused->handle->resource) == server->panel_client;
}

static void select_workspace(struct server *server, unsigned workspace, bool move_window) {
    cancel_switcher(server);
    if (server->locked || (server->focused_layer && (move_window || !panel_owns_on_demand_focus(server))) ||
            workspace >= virtual_desktops_count(server->desktops)
            || workspace == server->workspace) {
        return;
    }
    struct window *current = move_window ? keyboard_focused_window(server)
        : next_workspace_window(server, &server->mapped_windows);
    if (move_window && (!current || current->desktops_forced)) {
        return;
    }
    cancel_touches(server);
    if (current) {
        set_window_activated(current, false);
        if (move_window) {
            // "Window to Desktop N": that desktop only (Workspace::slotWindowToDesktop).
            current->desktops = window_desktops_only(workspace);
        }
    }
    struct wlr_box slide_layout;
    wlr_output_layout_get_box(server->layout, NULL, &slide_layout);
    struct wlr_scene_tree *const slide_layers[] = {server->layers[WINDOWS], server->layers[FULLSCREEN]};
    effects_scene_desktop_switching(server->effects, slide_layers, 2, workspace > server->workspace ? 1 : -1,
        slide_layout);
    server->workspace = workspace;
    if (server->showing_desktop) {
        // Show desktop belongs to the workspace it was asked on.
        server->showing_desktop = false;
        kwin_facade_showing_desktop_changed(server->kwin_facade);
    }
    revoke_activation_tokens(server);
    finish_window_grab(server);
    raise_fullscreen(server, NULL);
    virtual_desktops_set_current(server->desktops, workspace);
    wlr_seat_pointer_end_grab(server->seat);
    wlr_seat_keyboard_end_grab(server->seat);
    server->focused_layer = NULL;
    wlr_seat_pointer_clear_focus(server->seat);
    wlr_seat_keyboard_clear_focus(server->seat);
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        wlr_scene_node_set_enabled(&window->tree->node, window_visible(window));
        update_window_suspension(window);
    }
    update_idle_inhibition(server);
    if (move_window) focus_window(server, current);
    else restore_focus(server);
}

static void activate_panel_workspace(void *data, unsigned workspace) {
    select_workspace(data, workspace, false);
}

// A desktop added before others moves their windows' positions up by one (tracker #1017, K7).
static void desktop_created(void *data, unsigned position) {
    struct server *server = data;
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        window->desktops = window_desktops_inserted(window->desktops, position);
    }
    server->workspace = virtual_desktops_current(server->desktops);
}

// A removed desktop's windows go where KWin's Workspace puts them: the desktop that took its
// place, or the last one. When it was the current desktop, that one becomes current too, so its
// windows stay in view.
static void desktop_removed(void *data, unsigned position, const char *id) {
    (void)id;
    struct server *server = data;
    const unsigned fallback = virtual_desktops_fallback(server->desktops, position);
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        window->desktops = window_desktops_removed(window->desktops, position, fallback);
    }
    const unsigned current = virtual_desktops_current(server->desktops);
    const bool switched = current != server->workspace || position == current;
    server->workspace = current;
    // Windows that came over to the current desktop show even when it stayed current.
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        wlr_scene_node_set_enabled(&window->tree->node, window_visible(window));
        update_window_suspension(window);
    }
    sync_taskbar_windows(server);
    update_idle_inhibition(server);
    if (switched) restore_focus(server);
}

static void focus_lock_surface(struct server *server, struct wlr_surface *preferred) {
    struct lock_surface *surface;
    struct wlr_surface *candidate = NULL;
    wl_list_for_each(surface, &server->lock_surfaces, link) {
        struct wlr_surface *handle = surface->handle->surface;
        struct output *output = output_for(server, surface->handle->output);
        if (handle->mapped && output && output->handle->enabled) {
            if (handle == preferred) {
                keyboard_enter(server, handle);
                return;
            }
            if (!candidate) {
                candidate = handle;
            }
        }
    }
    if (candidate) {
        keyboard_enter(server, candidate);
    } else {
        wlr_seat_keyboard_notify_clear_focus(server->seat);
    }
}

static void lock_surface_map(struct wl_listener *listener, void *data) {
    (void)data;
    struct lock_surface *surface = wl_container_of(listener, surface, map);
    focus_lock_surface(surface->server, surface->server->seat->keyboard_state.focused_surface);
}

static void lock_surface_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    struct lock_surface *surface = wl_container_of(listener, surface, unmap);
    if (surface->server->locked) {
        focus_lock_surface(surface->server, surface->server->seat->keyboard_state.focused_surface);
    }
}

static void lock_surface_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct lock_surface *surface = wl_container_of(listener, surface, destroy);
    wl_list_remove(&surface->map.link);
    wl_list_remove(&surface->unmap.link);
    wl_list_remove(&surface->destroy.link);
    wl_list_remove(&surface->link);
    wlr_scene_node_destroy(&surface->tree->node);
    free(surface);
}

static void new_lock_surface(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, lock_surface);
    struct wlr_session_lock_surface_v1 *handle = data;
    struct lock_surface *surface = calloc(1, sizeof(*surface));
    if (!surface) {
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    surface->tree = wlr_scene_tree_create(server->layers[LOCK]);
    if (!surface->tree) {
        free(surface);
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    if (!wlr_scene_subsurface_tree_create(surface->tree, handle->surface)) {
        wlr_scene_node_destroy(&surface->tree->node);
        free(surface);
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    surface->server = server;
    surface->handle = handle;
    wl_list_insert(&server->lock_surfaces, &surface->link);
    listen_wayland(&handle->surface->events.map, &surface->map, lock_surface_map);
    listen_wayland(&handle->surface->events.unmap, &surface->unmap, lock_surface_unmap);
    listen_wayland(&handle->events.destroy, &surface->destroy, lock_surface_destroy);
    arrange_lock_surfaces(server);
}

static void reset_idle_lock(struct server *server) {
    if (server->idle_lock_timer && wl_event_source_timer_update(server->idle_lock_timer,
            server->locked ? 0 : server->idle_lock_delay_ms) < 0) {
        wlr_log(WLR_ERROR, "Could not update the idle lock timer");
    }
}

static bool output_commit_dpms(struct output *output, bool on) {
    struct server *server = output->server;
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, on);
    bool committed;
    if (!on) {
        committed = wlr_output_commit_state(output->handle, &state);
    } else {
        if (!output->handle->current_mode && !wl_list_empty(&output->handle->modes)) {
            // Back to the mode it had when it was blanked, when the display still offers it; else its preferred one.
            struct wlr_output_mode *mode, *wake_mode = NULL;
            wl_list_for_each(mode, &output->handle->modes, link) {
                if (output->blank_state.valid && mode->width == output->blank_state.width
                        && mode->height == output->blank_state.height
                        && mode->refresh == output->blank_state.refresh) {
                    wake_mode = mode;
                    break;
                }
            }
            wlr_output_state_set_mode(&state, wake_mode ? wake_mode : wlr_output_preferred_mode(output->handle));
        }
        struct wlr_scene_output *view = wlr_scene_get_scene_output(server->scene, output->handle);
        if (view) {
            wlr_damage_ring_add_whole(&view->damage_ring);
        }
        if (server->locked) {
            // The desktop layers are hidden. Wake with a fresh buffer so the
            // first frame cannot show a pre-lock desktop buffer.
            committed = view && wlr_scene_output_build_state(view, &state, NULL)
                && (state.committed & WLR_OUTPUT_STATE_BUFFER) && state.buffer
                && wlr_output_commit_state(output->handle, &state);
        } else {
            committed = wlr_output_commit_state(output->handle, &state);
        }
    }
    wlr_output_state_finish(&state);
    return committed;
}

static void output_set_dpms(struct output *output, bool on) {
    struct server *server = output->server;
    if (on == !output->dpms_off) {
        return;
    }
    if (!on && !output->handle->enabled) {
        return; // already off for another reason
    }
    if (!on) {
        // Kept so saved layouts count it as on, and so it wakes in the same mode (tracker #1040, item 03).
        struct wlr_box box = {0};
        wlr_output_layout_get_box(server->layout, output->handle, &box);
        output->blank_state.valid = true;
        output->blank_state.x = box.x;
        output->blank_state.y = box.y;
        output->blank_state.width = output->handle->width;
        output->blank_state.height = output->handle->height;
        output->blank_state.refresh = output->handle->refresh;
        output->blank_state.scale = output->handle->scale;
        output->blank_state.transform = (int)output->handle->transform;
    }
    if (!output_commit_dpms(output, on)) {
        wlr_log(WLR_ERROR, "Could not %s display %s", on ? "wake" : "blank", output->handle->name);
        return;
    }
    output->dpms_off = !on;
    if (on) output->blank_state.valid = false;
    output->lock_frame_pending = false;
    output->lock_frame_presented = false;
    if (on) {
        arrange_layers(server);
        recover_floating_windows(server);
        arrange_lock_surfaces(server);
        wlr_output_schedule_frame(output->handle);
    } else if (server->focused_layer && server->focused_layer->output == output) {
        release_layer_focus(server->focused_layer);
    }
    wlr_log(WLR_INFO, "Display %s %s", output->handle->name, on ? "woke" : "blanked");
    sync_taskbar_windows(server);
    acknowledge_lock(server);
    if (server->dpms) {
        dpms_output_changed(server->dpms, output);
    }
}

static void wake_blanked_outputs(struct server *server) {
    bool woke = false;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->dpms_off) {
            output_set_dpms(output, true);
            woke = true;
        }
    }
    if (woke) {
        nightlight_apply(server, true);
    }
}

static void *dpms_lookup(void *data, struct wl_resource *resource) {
    struct server *server = data;
    struct wlr_output *handle = wlr_output_from_resource(resource);
    return handle ? output_for(server, handle) : NULL;
}

static bool dpms_supported(void *data, void *key) {
    (void)data;
    // Nested and headless displays are windows or fakes, not panels.
    return wlr_output_is_drm(((struct output *)key)->handle);
}

static bool dpms_is_on(void *data, void *key) {
    (void)data;
    return !((struct output *)key)->dpms_off;
}

static void dpms_request(void *data, void *key, bool on) {
    (void)data;
    output_set_dpms(key, on);
}

static uint64_t activity_clock_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

static void note_input_activity(struct server *server) {
    server->last_activity_ms = activity_clock_ms();
    wake_blanked_outputs(server);
    update_idle_inhibition(server);
    wlr_idle_notifier_v1_notify_activity(server->idle_notifier, server->seat);
    if (!server->locked) {
        reset_idle_lock(server);
    }
}

static void recover_panel(struct server *server);
static void start_portal(struct server *server);

static void stop_volume_repeat(struct server *server) {
    if (server->volume_repeat_timer) {
        wl_event_source_remove(server->volume_repeat_timer);
        server->volume_repeat_timer = NULL;
    }
    server->volume_repeat_device = NULL;
    server->volume_repeat_key = 0;
}

static void set_locked(struct server *server, bool locked) {
    overview_close(server->overview);
    if (locked) close_tile_editor(server); // TilesEditorEffect closes on screenAboutToLock
    cancel_switcher(server);
    if (locked && !server->locked) server->locker_recovery_attempted = false;
    if (locked) {
        // Bound screencopy resources are not revoked by global filtering alone.
        headless_host_revoke(server->headless_host);
        server->super_tap_device = NULL;
        stop_volume_repeat(server);
        if (server->confirm_session_exit && server->session_menu_pid) {
            server->session_exit_cancelled = true;
            kill(server->session_menu_pid, SIGTERM);
        }
        server->audio_pending = 0;
        if (server->audio_pid > 0) {
            kill(server->audio_pid, SIGKILL);
        }
        clear_pointer_constraint(server);
        stop_all_shares(server);
        launch_session_clear(server->launch);
        server->portal_restart_pending = false;
        stop_portal(server);
    }
    cancel_touches(server);
    const bool lock_changed = server->locked != locked;
    server->locked = locked;
    if (lock_changed && !locked && server->setups_reconcile_pending) {
        // A display change seen while locked gets its saved layout now (tracker #1040, item 03).
        server->setups_reconcile_pending = false;
        setups_schedule(server, true, false);
    }
    if (lock_changed) {
        screensaver_host_set_active(server->screensaver, locked);
        lock_logind_set_locked(server->lock_logind, locked);
        global_shortcuts_lock_changed(server->global_shortcuts);
        struct wl_resource *resource;
        wl_resource_for_each(resource, &server->shell_lock_resources) {
            if (wl_resource_get_version(resource) >= MYTOP_SHELL_LOCK_V1_ACTIVE_SINCE_VERSION) {
                mytop_shell_lock_v1_send_active(resource, locked);
            }
        }
    }
    if (locked) {
        // No prompt while locked: what is up and waiting is refused. A screenshot pick is cancelled.
        shot_pick_abort(server);
        prompt_refresh(server);
        revoke_activation_tokens(server);
        if (server->settings_client) {
            wl_client_destroy(server->settings_client);
        }
    }
    update_idle_inhibition(server);
    reset_idle_lock(server);
    finish_window_grab(server);
    wlr_seat_pointer_end_grab(server->seat);
    wlr_seat_keyboard_end_grab(server->seat);
    wlr_seat_pointer_clear_focus(server->seat);
    wlr_seat_keyboard_clear_focus(server->seat);
    wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
    for (size_t i = 0; i < LOCK; i++) {
        wlr_scene_node_set_enabled(&server->layers[i]->node, !locked);
    }
    wlr_scene_node_set_enabled(&server->layers[LOCK]->node, locked);
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        update_window_suspension(window);
    }

    bool enabled_output = false;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        output->lock_frame_pending = false;
        output->lock_frame_presented = false;
        if (!locked && output->deferred_enable) {
            const struct output_settings *settings = output_config_lookup(server->output_config, output->handle->name);
            if (configure_output(output->handle, true, default_scale_for(server, output->handle), settings)) {
                output->deferred_enable = false;
                output_order_update(server->output_order, &output->order_entry,
                    output->handle->name, output->handle->global != NULL, true);
                enabled_output = true;
                log_output_configuration(server, output->handle);
            } else {
                wlr_log(WLR_ERROR, "Could not enable %s after unlock", output->handle->name);
            }
        }
        if (output->handle->enabled) {
            if (locked) {
                struct wlr_scene_output *view = wlr_scene_get_scene_output(server->scene, output->handle);
                if (view) {
                    // A new lock epoch needs a presentation even if its scene was already hidden.
                    wlr_damage_ring_add_whole(&view->damage_ring);
                }
            }
            wlr_output_schedule_frame(output->handle);
        }
    }
    if (locked) {
        // Entering a different client would otherwise publish the old selection to it.
        uint32_t serial = wl_display_next_serial(server->display);
        wlr_seat_set_selection(server->seat, NULL, serial);
        wlr_seat_set_primary_selection(server->seat, NULL, serial);
    } else {
        if (enabled_output) {
            arrange_layers(server);
            recover_floating_windows(server);
            sync_taskbar_windows(server);
        }
        restore_focus(server);
        recover_panel(server);
        if (server->portal_pid) {
            server->portal_restart_pending = true;
        } else {
            start_portal(server);
        }
    }
}

static void lock_unlocked(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, lock_unlock);
    if (!server->sleep_veil) {
        set_locked(server, false);
    }
}

static void lock_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, lock_destroy);
    wl_list_remove(&server->lock_surface.link);
    wl_list_remove(&server->lock_unlock.link);
    wl_list_remove(&server->lock_destroy.link);
    server->lock = NULL;
    if (server->locked) {
        wlr_seat_pointer_clear_focus(server->seat);
        wlr_seat_keyboard_clear_focus(server->seat);
        wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
        wlr_log(WLR_ERROR, "Lock client ended without unlocking; the desktop remains hidden");
    }
}

static void new_lock(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_lock);
    struct wlr_session_lock_v1 *lock = data;
    if (server->lock || wl_resource_get_client(lock->resource) != server->lock_client) {
        wlr_session_lock_v1_destroy(lock);
        return;
    }
    server->lock = lock;
    server->lock_acknowledged = false;
    listen_wayland(&lock->events.new_surface, &server->lock_surface, new_lock_surface);
    listen_wayland(&lock->events.unlock, &server->lock_unlock, lock_unlocked);
    listen_wayland(&lock->events.destroy, &server->lock_destroy, lock_destroyed);
    // The supervisor may already have presented the lock veil while the
    // client was starting. Starting the protocol must not erase those
    // presentation results or require damage on an otherwise unchanged output.
    if (!server->locked) {
        set_locked(server, true);
    }
    acknowledge_lock(server);
}

static bool attach_lock_client(struct server *server, int fd);
static bool attach_panel_client(struct server *server, int fd);

static void private_channel_close(struct server *server) {
    if (server->private_channel_source) {
        wl_event_source_remove(server->private_channel_source);
        server->private_channel_source = NULL;
    }
    if (server->private_channel >= 0) {
        close(server->private_channel);
        server->private_channel = -1;
    }
}

// A request from the desktop session for a fresh private connection (tracker #1031, #1040).
static int private_channel_readable(int fd, uint32_t mask, void *data) {
    struct server *server = data;
    const int r = private_reconnect_read_request(fd);
    if (r == -EAGAIN) return 0;
    if (r == -EPROTO) {
        private_reconnect_reply(fd, -1, "not a request");
        return 0;
    }
    if (r <= 0) {
        // Closed by the desktop session, or broken: no more requests come.
        (void)mask;
        private_channel_close(server);
        return 0;
    }
    char why[160];
    if (!private_reconnect_allow(&server->private_reconnect, activity_clock_ms(), server->desktop_session_pid != 0,
            server->panel_client != NULL, why, sizeof(why))) {
        wlr_log(WLR_INFO, "Refused the desktop session a new private Wayland connection: %s", why);
        private_reconnect_reply(fd, -1, why);
        return 0;
    }
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) < 0) {
        snprintf(why, sizeof(why), "could not open a connection: %s", strerror(errno));
        wlr_log(WLR_ERROR, "Refused the desktop session a new private Wayland connection: %s", why);
        private_reconnect_reply(fd, -1, why);
        return 0;
    }
    if (!attach_panel_client(server, pair[0])) {
        close(pair[1]);
        wlr_log(WLR_ERROR, "Could not register a new private Wayland client for the desktop session");
        private_reconnect_reply(fd, -1, "the compositor could not register the client");
        return 0;
    }
    const int sent = private_reconnect_reply(fd, pair[1], NULL);
    close(pair[1]);
    if (sent < 0) {
        wlr_log(WLR_ERROR, "Could not pass the new private connection to the desktop session: %s", strerror(-sent));
        wl_client_destroy(server->panel_client);
        return 0;
    }
    wlr_log(WLR_INFO, "Gave the desktop session a new private Wayland connection");
    return 0;
}

enum child_kind { APP_CHILD, LAUNCHER_CHILD, LOCKER_CHILD, PANEL_CHILD, NOTIFICATIONS_CHILD, POLKIT_AGENT_CHILD, ACTIVATION_ENVIRONMENT_CHILD, OPEN_HOME_CHILD, DESKTOP_SESSION_CHILD, SESSION_MENU_CHILD,
    VOLUME_UP_CHILD, VOLUME_DOWN_CHILD, MUTE_CHILD, MIC_MUTE_CHILD };

static void start_child(struct server *server, const char *path, enum child_kind kind) {
    if (kind == PANEL_CHILD && (server->panel_pid || server->panel_client)) {
        return;
    }
    if (kind == SESSION_MENU_CHILD && server->session_menu_pid) {
        return;
    }
    const bool locker = kind == LOCKER_CHILD;
    const bool private_panel = (kind == PANEL_CHILD ||
        (kind == DESKTOP_SESSION_CHILD && server->private_desktop_session)) &&
        (server->workspaces || server->taskbar);
    if (locker && (server->locker_pid || server->lock_client || server->lock)) {
        return;
    }
    if (locker && !server->locked) {
        set_locked(server, true);
    }
    struct child_process *child = calloc(1, sizeof(*child));
    if (!child) {
        wlr_log(WLR_ERROR, "Could not track child process %s", path);
        return;
    }
    int connection[2] = {-1, -1};
    if ((locker || private_panel) && socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, connection) < 0) {
        wlr_log(WLR_ERROR, "Could not open the private connection for %s: %s", path, strerror(errno));
        free(child);
        return;
    }
    if ((locker && !attach_lock_client(server, connection[0]))
            || (private_panel && !attach_panel_client(server, connection[0]))) {
        wlr_log(WLR_ERROR, "Could not register the private Wayland client for %s", path);
        close(connection[1]);
        free(child);
        return;
    }
    char *desktop_variables[] = {
        "QT_QPA_PLATFORM", "QT_QPA_PLATFORMTHEME", "QT_ACCESSIBILITY", "XDG_MENU_PREFIX",
        "PLASMA_PLATFORM", "QT_QUICK_CONTROLS_MOBILE",
    };
    char *command[8 + sizeof(desktop_variables) / sizeof(desktop_variables[0])] = {(char *)path, NULL};
    const char *x11_display = kind == APP_CHILD || kind == LAUNCHER_CHILD || kind == DESKTOP_SESSION_CHILD ||
        kind == OPEN_HOME_CHILD || kind == ACTIVATION_ENVIRONMENT_CHILD ? server->x11_display : NULL;
    if (kind == PANEL_CHILD && server->panel_config) {
        command[1] = "--config";
        command[2] = (char *)server->panel_config;
        if (server->panel_style) {
            command[3] = "--style";
            command[4] = (char *)server->panel_style;
        }
    } else if (kind == SESSION_MENU_CHILD && server->confirm_session_exit) {
        command[1] = "--title";
        command[2] = "Sign out";
        command[3] = "--yesno";
        command[4] = "Sign out of this session and return to the login screen?";
    } else if (kind == ACTIVATION_ENVIRONMENT_CHILD) {
        command[1] = "--systemd";
        command[2] = "WAYLAND_DISPLAY";
        command[3] = "XDG_CURRENT_DESKTOP";
        command[4] = "XDG_SESSION_TYPE";
        command[5] = "XDG_SESSION_DESKTOP";
        size_t next = 6;
        // The user bus can retain DISPLAY from an earlier desktop session.
        command[next++] = x11_display ? "DISPLAY" : "DISPLAY=";
        // Plasma's toolkit and shell overrides belong to this session's children.
        // The systemd user manager can survive logout and start stock Plasma later.
        const char *desktop = getenv("XDG_SESSION_DESKTOP");
        if (!desktop || strcmp(desktop, "mytop-native-lavender") != 0) {
            for (size_t i = 0; i < sizeof(desktop_variables) / sizeof(desktop_variables[0]); i++) {
                if (getenv(desktop_variables[i])) {
                    command[next++] = desktop_variables[i];
                }
            }
        }
    } else if (kind == LAUNCHER_CHILD && server->launcher_takes_output) {
        struct wlr_output *output = launcher_output(server);
        if (output && output->enabled) {
            command[1] = output->name;
        }
    } else if (kind == OPEN_HOME_CHILD) {
        command[1] = getenv("HOME");
        child->open_home_command = path;
    } else if (kind == VOLUME_UP_CHILD || kind == VOLUME_DOWN_CHILD) {
        child->audio_shortcut = true;
        command[1] = "set-volume";
        if (kind == VOLUME_UP_CHILD) {
            command[2] = "--limit";
            command[3] = "1.0";
            command[4] = "@DEFAULT_AUDIO_SINK@";
            command[5] = "5%+";
        } else {
            command[2] = "@DEFAULT_AUDIO_SINK@";
            command[3] = "5%-";
        }
    } else if (kind == MUTE_CHILD || kind == MIC_MUTE_CHILD) {
        child->audio_shortcut = true;
        command[1] = "set-mute";
        command[2] = kind == MIC_MUTE_CHILD ? "@DEFAULT_AUDIO_SOURCE@" : "@DEFAULT_AUDIO_SINK@";
        command[3] = "toggle";
    }
    // The private desktop session also gets a channel for a fresh private connection after a shell restart.
    int channel[2] = {-1, -1};
    if (kind == DESKTOP_SESSION_CHILD && private_panel && server->private_channel < 0
            && socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, channel) < 0) {
        wlr_log(WLR_ERROR, "Could not open the private reconnection channel: %s; a restarted shell will use the "
            "public socket", strerror(errno));
        channel[0] = channel[1] = -1;
    }
    int error = spawn_session_client_with_channel(&child->pid, command, server->display_socket, x11_display,
        connection[0], connection[1], channel[0], channel[1], false);
    if (connection[1] >= 0) {
        close(connection[1]);
    }
    if (channel[1] >= 0) {
        close(channel[1]);
    }
    if (channel[0] >= 0) {
        server->private_channel_source = error ? NULL : wl_event_loop_add_fd(wl_display_get_event_loop(server->display),
            channel[0], WL_EVENT_READABLE, private_channel_readable, server);
        if (server->private_channel_source) {
            server->private_channel = channel[0];
        } else {
            close(channel[0]);
        }
    }
    if (error) {
        if (locker) {
            wl_client_destroy(server->lock_client);
        } else if (private_panel) {
            wl_client_destroy(server->panel_client);
        }
        wlr_log(WLR_ERROR, "Could not start %s: %s", path, strerror(error));
        free(child);
        return;
    }
    if (locker) {
        server->locker_pid = child->pid;
    } else if (kind == PANEL_CHILD) {
        server->panel_pid = child->pid;
        server->panel_started = (struct timespec){0};
        clock_gettime(CLOCK_MONOTONIC, &server->panel_started);
    } else if (kind == NOTIFICATIONS_CHILD) {
        server->notifications_pid = child->pid;
    } else if (kind == POLKIT_AGENT_CHILD) {
        server->polkit_agent_pid = child->pid;
    } else if (kind == DESKTOP_SESSION_CHILD) {
        server->desktop_session_pid = child->pid;
        if (private_panel) {
            wlr_log(WLR_INFO, "Started %s with a private Wayland connection", path);
        }
    } else if (kind == ACTIVATION_ENVIRONMENT_CHILD) {
        server->activation_pid = child->pid;
    } else if (kind == SESSION_MENU_CHILD) {
        server->session_exit_cancelled = false;
        server->session_menu_pid = child->pid;
    }
    if (child->audio_shortcut) {
        server->audio_pid = child->pid;
    }
    wl_list_insert(&server->children, &child->link);
}

static bool start_desktop_components(struct server *server) {
    if (server->desktop_session && server->activation_environment && !server->activation_ready) {
        wlr_log(WLR_ERROR, "Cannot start the desktop session because its display was not published");
        return false;
    }
    if (server->portal_launcher && server->activation_environment && !server->activation_ready) {
        wlr_log(WLR_ERROR, "ScreenCast disabled because the desktop activation environment was not published");
    }
    start_portal(server);
    if (server->desktop_session) {
        start_child(server, server->desktop_session, DESKTOP_SESSION_CHILD);
        if (!server->desktop_session_pid) {
            return false;
        }
        wlr_log(WLR_INFO, "Started desktop session %s", server->desktop_session);
    }
    if (server->panel) {
        start_child(server, server->panel, PANEL_CHILD);
    }
    if (server->polkit_agent) {
        start_child(server, server->polkit_agent, POLKIT_AGENT_CHILD);
    }
    if (server->notifications) {
        start_child(server, server->notifications, NOTIFICATIONS_CHILD);
    }
    return true;
}

static int finish_activation(void *data) {
    struct server *server = data;
    wl_event_source_remove(server->activation_timer);
    server->activation_timer = NULL;
    if (server->activation_pid) {
        wlr_log(WLR_ERROR, "Desktop activation environment update timed out");
        kill(server->activation_pid, SIGKILL);
    }
    if (!start_desktop_components(server)) {
        server->desktop_session_status = EXIT_FAILURE;
        wl_display_terminate(server->display);
    }
    return 0;
}

static bool idle_surface_visible(struct server *server, struct wlr_surface *surface) {
    if (!surface->mapped) return false;
    struct wlr_surface *root = popup_root_surface(surface);
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window->surface == root) return window_visible(window);
    }
    return true;
}

static bool update_idle_inhibition_except(struct server *server, const struct wlr_idle_inhibitor_v1 *except) {
    // A client that called org.freedesktop.ScreenSaver.Inhibit keeps the screen awake.
    bool inhibited = !server->locked && server->screensaver_inhibited;
    if (!server->locked) {
        struct wlr_idle_inhibitor_v1 *inhibitor;
        wl_list_for_each(inhibitor, &server->idle_inhibit->inhibitors, link) {
            if (inhibitor == except) {
                continue;
            }
            struct wlr_surface *surface = inhibitor->surface;
            struct wlr_surface_output *surface_output;
            if (!idle_surface_visible(server, surface)) {
                continue;
            }
            wl_list_for_each(surface_output, &surface->current_outputs, link) {
                if (surface_output->output->enabled) {
                    inhibited = true;
                    break;
                }
            }
            if (inhibited) {
                break;
            }
        }
    }
    if (inhibited != server->idle_inhibited) {
        server->idle_inhibited = inhibited;
        wlr_idle_notifier_v1_set_inhibited(server->idle_notifier, inhibited);
        if (!inhibited && !server->locked) {
            reset_idle_lock(server);
        }
    }
    return inhibited;
}

static bool update_idle_inhibition(struct server *server) {
    return update_idle_inhibition_except(server, NULL);
}

static void idle_inhibitor_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct idle_inhibitor_watch *watch = wl_container_of(listener, watch, destroy);
    // wlroots emits destroy before unlinking the inhibitor.
    update_idle_inhibition_except(watch->server, watch->handle);
    wl_list_remove(&watch->destroy.link);
    free(watch);
}

static void new_idle_inhibitor(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_idle_inhibitor);
    struct wlr_idle_inhibitor_v1 *inhibitor = data;
    struct idle_inhibitor_watch *watch = calloc(1, sizeof(*watch));
    if (!watch) {
        wl_resource_post_no_memory(inhibitor->resource);
        return;
    }
    watch->server = server;
    watch->handle = inhibitor;
    listen_wayland(&inhibitor->events.destroy, &watch->destroy, idle_inhibitor_destroy);
    update_idle_inhibition(server);
}

static int lock_on_idle(void *data) {
    struct server *server = data;
    bool was_inhibited = server->idle_inhibited;
    if (update_idle_inhibition(server) || was_inhibited) {
        reset_idle_lock(server);
        return 0;
    }
    if (!server->locked && server->locker) {
        start_child(server, server->locker, LOCKER_CHILD);
    }
    return 0;
}

static void recover_panel(struct server *server) {
    if (!server->panel_recovery_pending || server->locked ||
            (server->desktop_session && !server->desktop_session_pid)) {
        return;
    }
    server->panel_recovery_pending = false;
    server->panel_recovery_attempted = true;
    wlr_log(WLR_INFO, "Panel exited unexpectedly; relaunching it once");
    start_child(server, server->panel, PANEL_CHILD);
}

static void restart_locker_after_resume(struct server *server) {
    if (!server->resume_locker_pending || server->sleep_veil ||
            server->locker_pid || server->lock_client || server->lock) {
        return;
    }
    server->resume_locker_pending = false;
    start_child(server, server->locker, LOCKER_CHILD);
}

bool sleep_veil_begin(struct server *server) {
    if (!server->locker) {
        return false;
    }
    if (!server->sleep_veil) {
        server->sleep_veil = true;
        server->resume_locker_pending = false;
        set_locked(server, true);
        start_child(server, server->locker, LOCKER_CHILD);
    }
    return true;
}

void sleep_veil_end(struct server *server) {
    if (!server->sleep_veil) {
        return;
    }
    // Reject any queued pre-resume authentication before dropping the veil guard.
    if (server->lock_client) {
        wl_client_destroy(server->lock_client);
    }
    if (server->locker_pid) {
        // This locker cannot authenticate after its private client is revoked.
        // A hung helper must not prevent the replacement from starting.
        kill(server->locker_pid, SIGKILL);
    }
    server->sleep_veil = false;
    server->resume_locker_pending = true;
    // Displays may have changed while asleep (a dock, a lid): their saved layout follows at unlock.
    server->setups_reconcile_pending = true;
    restart_locker_after_resume(server);
}

static int audio_shortcut_timed_out(void *data) {
    struct server *server = data;
    if (server->audio_pid > 0) {
        wlr_log(WLR_ERROR, "Audio shortcut timed out; discarding queued adjustments");
        stop_volume_repeat(server);
        server->audio_pending = 0;
        kill(server->audio_pid, SIGKILL);
    }
    return 0;
}

static void run_pending_audio(struct server *server) {
    if (server->locked || (server->desktop_session && !server->desktop_session_pid)) {
        server->audio_pending = 0;
        return;
    }
    while (!server->audio_pid && server->audio_pending) {
        enum child_kind next = server->audio_queue[0];
        --server->audio_pending;
        memmove(server->audio_queue, server->audio_queue + 1,
            server->audio_pending * sizeof(server->audio_queue[0]));
        start_child(server, server->wpctl, next);
        if (!server->audio_pid) {
            stop_volume_repeat(server);
            server->audio_pending = 0;
            return;
        }
        struct wl_event_loop *loop = wl_display_get_event_loop(server->display);
        server->audio_timer = wl_event_loop_add_timer(loop, audio_shortcut_timed_out, server);
        if (!server->audio_timer || wl_event_source_timer_update(server->audio_timer, 2000) != 0) {
            if (server->audio_timer) {
                wl_event_source_remove(server->audio_timer);
                server->audio_timer = NULL;
            }
            wlr_log(WLR_ERROR, "Could not monitor wpctl; discarding queued audio shortcuts");
            stop_volume_repeat(server);
            server->audio_pending = 0;
            kill(server->audio_pid, SIGKILL);
        }
    }
}

static int repeat_volume_shortcut(void *data) {
    struct server *server = data;
    if (server->locked || (server->desktop_session && !server->desktop_session_pid)) {
        stop_volume_repeat(server);
        return 0;
    }
    if (!server->audio_pid && !server->audio_pending) {
        server->audio_queue[server->audio_pending++] =
            server->volume_repeat_key == VOLUME_UP_KEY ? VOLUME_UP_CHILD : VOLUME_DOWN_CHILD;
        run_pending_audio(server);
    }
    if (server->volume_repeat_timer &&
            wl_event_source_timer_update(server->volume_repeat_timer, 120) != 0) {
        stop_volume_repeat(server);
    }
    return 0;
}

static void start_volume_repeat(struct device *device, uint32_t key) {
    struct server *server = device->server;
    stop_volume_repeat(server);
    struct wl_event_loop *loop = wl_display_get_event_loop(server->display);
    server->volume_repeat_timer = wl_event_loop_add_timer(loop, repeat_volume_shortcut, server);
    if (!server->volume_repeat_timer) return;
    server->volume_repeat_device = device;
    server->volume_repeat_key = key;
    if (wl_event_source_timer_update(server->volume_repeat_timer, 450) != 0) {
        stop_volume_repeat(server);
    }
}

static int reap_children(int signal, void *data) {
    (void)signal;
    struct server *server = data;
    bool panel_exited = false;
    bool restart_portal = false;
    bool recover_locker = false;
    bool restart_input_method = false;
    bool desktop_session_ended = false;
    struct child_process *child, *next;
    wl_list_for_each_safe(child, next, &server->children, link) {
        if (server->portal_pid == child->pid || child->share || child->compartment_view) {
            siginfo_t info = {0};
            int result;
            do {
                result = waitid(P_PID, child->pid, &info, WEXITED | WNOHANG | WNOWAIT);
            } while (result < 0 && errno == EINTR);
            if (result == 0 && info.si_pid == 0) {
                continue;
            }
            if (result == 0) {
                // The leader's PID still names our process group until it is reaped.
                if (child->share || child->compartment_view) {
                    kill(-child->pid, SIGKILL);
                } else {
                    stop_portal(server);
                }
            } else if (errno != ECHILD) {
                continue;
            }
        }
        int child_status;
        pid_t exited;
        do {
            exited = waitpid(child->pid, &child_status, WNOHANG);
        } while (exited < 0 && errno == EINTR);
        if (exited != child->pid && !(exited < 0 && errno == ECHILD)) {
            continue;
        }
        if (server->locker_pid == child->pid) {
            server->locker_pid = 0;
            if (server->lock_client) {
                // Revoke the connection even if the locker passed its fd to a subprocess.
                wl_client_destroy(server->lock_client);
            }
            if (server->locked && !server->resume_locker_pending) {
                if (!server->sleep_veil && !server->locker_recovery_attempted) {
                    server->locker_recovery_attempted = true;
                    recover_locker = true;
                }
                if (exited == child->pid && WIFEXITED(child_status)) {
                    wlr_log(WLR_ERROR, "Locker exited with status %d while locked; press Super+Escape to retry",
                        WEXITSTATUS(child_status));
                } else if (exited == child->pid && WIFSIGNALED(child_status)) {
                    wlr_log(WLR_ERROR, "Locker was terminated by signal %d while locked; press Super+Escape to retry",
                        WTERMSIG(child_status));
                } else {
                    wlr_log(WLR_ERROR, "Locker exited while locked; press Super+Escape to retry");
                }
            }
        } else if (server->panel_pid == child->pid) {
            panel_exited = true;
            server->panel_pid = 0;
            if (server->panel_client) {
                wl_client_destroy(server->panel_client);
            }
            const bool failed = exited == child->pid &&
                (!WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0);
            if (exited == child->pid && WIFSIGNALED(child_status)) {
                wlr_log(WLR_ERROR, "Panel was terminated by signal %d", WTERMSIG(child_status));
            } else if (failed && WIFEXITED(child_status)) {
                wlr_log(WLR_ERROR, "Panel exited with status %d", WEXITSTATUS(child_status));
            }
            struct timespec now;
            if (server->panel_started.tv_sec > 0 && clock_gettime(CLOCK_MONOTONIC, &now) == 0 &&
                    (now.tv_sec - server->panel_started.tv_sec > 60 ||
                     (now.tv_sec - server->panel_started.tv_sec == 60 &&
                      now.tv_nsec >= server->panel_started.tv_nsec))) {
                server->panel_recovery_attempted = false;
            }
            server->panel_recovery_pending = failed && !server->panel_recovery_attempted;
        } else if (child->input_method) {
            restart_input_method |= input_method_exited(server, child->pid,
                exited == child->pid && WIFSIGNALED(child_status));
        } else if (server->polkit_agent_pid == child->pid) {
            server->polkit_agent_pid = 0;
            wlr_log(WLR_ERROR, "The desktop authentication agent exited");
        } else if (server->notifications_pid == child->pid) {
            server->notifications_pid = 0;
        } else if (child->compartment_view) {
            struct compartment_view *view = child->compartment_view;
            view->pid = 0;
            if (view->client) wl_client_destroy(view->client);
            if (exited == child->pid && WIFEXITED(child_status) && WEXITSTATUS(child_status) != 0) {
                wlr_log(WLR_ERROR, "Compartment viewer exited with status %d", WEXITSTATUS(child_status));
            }
        } else if (child->share) {
            struct window_share *share = child->share;
            const bool grant_revoked = share->window == NULL;
            share->pid = 0;
            if (share->stop_timer) {
                wl_event_source_remove(share->stop_timer);
                share->stop_timer = NULL;
            }
            stop_capture(share);
            if (exited == child->pid && WIFEXITED(child_status) && WEXITSTATUS(child_status) != 0) {
                wlr_log(WLR_ERROR, "Window sharing client exited with status %d", WEXITSTATUS(child_status));
            } else if (exited == child->pid && WIFSIGNALED(child_status)) {
                const int signal_number = WTERMSIG(child_status);
                if (!grant_revoked || (signal_number != SIGTERM && signal_number != SIGKILL)) {
                    wlr_log(WLR_ERROR, "Window sharing client was terminated by signal %d", signal_number);
                }
            }
        } else if (server->portal_pid == child->pid) {
            server->portal_pid = 0;
            stop_portal(server);
            if (exited == child->pid && WIFEXITED(child_status) && WEXITSTATUS(child_status) != 0) {
                wlr_log(WLR_ERROR, "ScreenCast backend exited with status %d", WEXITSTATUS(child_status));
            }
            restart_portal = server->portal_restart_pending;
            server->portal_restart_pending = false;
        } else if (server->session_menu_pid == child->pid) {
            server->session_menu_pid = 0;
            if (server->confirm_session_exit && !server->session_exit_cancelled && !server->locked &&
                    exited == child->pid &&
                    WIFEXITED(child_status) && WEXITSTATUS(child_status) == 0) {
                wl_display_terminate(server->display);
            }
            if (exited == child->pid && WIFEXITED(child_status) && WEXITSTATUS(child_status) != 0 &&
                    !(server->confirm_session_exit && WEXITSTATUS(child_status) == 1)) {
                wlr_log(WLR_ERROR, "Session menu exited with status %d", WEXITSTATUS(child_status));
            } else if (exited == child->pid && WIFSIGNALED(child_status)) {
                wlr_log(WLR_ERROR, "Session menu was terminated by signal %d", WTERMSIG(child_status));
            }
        } else if (server->activation_pid == child->pid) {
            server->activation_pid = 0;
            server->activation_ready = server->activation_timer && exited == child->pid &&
                WIFEXITED(child_status) && WEXITSTATUS(child_status) == 0;
            if (server->activation_timer && !server->activation_ready) {
                wlr_log(WLR_ERROR, "Could not publish the desktop activation environment");
            }
        } else if (server->desktop_session_pid == child->pid) {
            server->desktop_session_pid = 0;
            desktop_session_ended = true;
            private_channel_close(server);
            if (server->private_desktop_session && server->panel_client) {
                wl_client_destroy(server->panel_client);
            }
            if (exited == child->pid && WIFEXITED(child_status)) {
                server->desktop_session_status = WEXITSTATUS(child_status);
                if (server->desktop_session_status != 0) {
                    wlr_log(WLR_ERROR, "Desktop session exited with status %d", server->desktop_session_status);
                }
            } else if (exited == child->pid && WIFSIGNALED(child_status)) {
                server->desktop_session_status = 128 + WTERMSIG(child_status);
                wlr_log(WLR_ERROR, "Desktop session was terminated by signal %d", WTERMSIG(child_status));
            } else {
                server->desktop_session_status = EXIT_FAILURE;
                wlr_log(WLR_ERROR, "Could not determine the desktop session exit status");
            }
            wl_display_terminate(server->display);
        } else if (child->audio_shortcut) {
            server->audio_pid = 0;
            if (server->audio_timer) {
                wl_event_source_remove(server->audio_timer);
                server->audio_timer = NULL;
            }
            if (exited == child->pid && WIFEXITED(child_status) && WEXITSTATUS(child_status) != 0) {
                // Adjustments queued before an audio service failure are stale.
                stop_volume_repeat(server);
                server->audio_pending = 0;
                wlr_log(WLR_ERROR, "Audio shortcut failed: wpctl exited with status %d",
                    WEXITSTATUS(child_status));
            } else if (exited == child->pid && WIFSIGNALED(child_status)) {
                stop_volume_repeat(server);
                server->audio_pending = 0;
                wlr_log(WLR_ERROR, "Audio shortcut failed: wpctl was terminated by signal %d",
                    WTERMSIG(child_status));
            }
        } else if (child->open_home_command && exited == child->pid) {
            if (WIFEXITED(child_status) && WEXITSTATUS(child_status) != 0) {
                wlr_log(WLR_ERROR, "Could not open the home folder: %s exited with status %d",
                    child->open_home_command, WEXITSTATUS(child_status));
            } else if (WIFSIGNALED(child_status)) {
                wlr_log(WLR_ERROR, "Could not open the home folder: %s was terminated by signal %d",
                    child->open_home_command, WTERMSIG(child_status));
            }
        }
        wl_list_remove(&child->link);
        free(child);
    }
    if (desktop_session_ended) return 0;
    if (restart_input_method) {
        start_input_method(server);
    }
    if (recover_locker && server->locker) {
        wlr_log(WLR_INFO, "Restarting the locker once without revealing the desktop");
        start_child(server, server->locker, LOCKER_CHILD);
    }
    run_pending_audio(server);
    if (server->activation_timer && !server->activation_pid) {
        finish_activation(server);
    }
    if (restart_portal && (!server->desktop_session || server->desktop_session_pid)) {
        start_portal(server);
    }
    restart_locker_after_resume(server);
    // A panel and its desktop session can exit in the same signal batch.
    recover_panel(server);
    if (panel_exited && !server->panel_pid && !server->panel_recovery_pending &&
            (!server->desktop_session || server->desktop_session_pid)) {
        wlr_log(WLR_INFO, "Panel exited; press Super+Shift+P to relaunch it");
    }
    return 0;
}

static bool size_capture_edges(struct wlr_scene_rect *const edges[4], struct wlr_box bounds) {
    const int thickness = 4;
    if (bounds.width < 2 * thickness || bounds.height < 2 * thickness) {
        return false;
    }
    const struct wlr_box positions[] = {
        {0, 0, bounds.width, thickness},
        {0, bounds.height - thickness, bounds.width, thickness},
        {0, 0, thickness, bounds.height},
        {bounds.width - thickness, 0, thickness, bounds.height},
    };
    for (size_t i = 0; i < sizeof(positions) / sizeof(positions[0]); i++) {
        struct wlr_scene_rect *edge = edges[i];
        wlr_scene_rect_set_size(edge, positions[i].width, positions[i].height);
        wlr_scene_node_set_position(&edge->node, positions[i].x, positions[i].y);
    }
    return true;
}

static bool size_capture_indicator(struct window_share *share, struct window *window) {
    return size_capture_edges(share->edges, window->ops->get_geometry(window));
}

static bool place_portal_indicator(struct output *output) {
    struct server *server = output->server;
    if (!output->handle->enabled || !wlr_output_layout_get(server->layout, output->handle)
            || !wlr_scene_get_scene_output(server->scene, output->handle)) {
        return false;
    }
    struct wlr_box bounds;
    wlr_output_layout_get_box(server->layout, output->handle, &bounds);
    if (!size_capture_edges(output->portal_edges, bounds)) {
        return false;
    }
    wlr_scene_node_set_position(&output->portal_indicator->node, bounds.x, bounds.y);
    return true;
}

static void update_portal_indicators(struct server *server) {
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->portal_capture_count && !place_portal_indicator(output)) {
            reset_portal_for_output_change(server);
            return;
        }
    }
}

static bool show_portal_indicator(struct output *output) {
    if (output->portal_indicator) {
        return place_portal_indicator(output);
    }
    struct wlr_scene_tree *indicator = wlr_scene_tree_create(output->server->layers[CAPTURE_INDICATOR]);
    if (!indicator) {
        return false;
    }
    output->portal_indicator = indicator;
    const float color[4] = {0.95f, 0.12f, 0.20f, 1.0f};
    for (size_t i = 0; i < sizeof(output->portal_edges) / sizeof(output->portal_edges[0]); i++) {
        output->portal_edges[i] = wlr_scene_rect_create(indicator, 0, 0, color);
        if (!output->portal_edges[i]) {
            goto fail;
        }
    }
    if (place_portal_indicator(output)) {
        wlr_output_schedule_frame(output->handle);
        return true;
    }
fail:
    wlr_scene_node_destroy(&indicator->node);
    output->portal_indicator = NULL;
    return false;
}

// Red while a window is shared to view; amber while it may also be controlled.
static const float view_indicator_color[4] = {0.95f, 0.12f, 0.20f, 1.0f};
static const float control_indicator_color[4] = {1.0f, 0.62f, 0.0f, 1.0f};

static bool show_capture_indicator(struct window_share *share, struct window *window) {
    struct wlr_scene_tree *indicator = wlr_scene_tree_create(share->server->layers[CAPTURE_INDICATOR]);
    if (!indicator) {
        return false;
    }
    const float *color = view_indicator_color;
    for (size_t i = 0; i < sizeof(share->edges) / sizeof(share->edges[0]); i++) {
        share->edges[i] = wlr_scene_rect_create(indicator, 0, 0, color);
        if (!share->edges[i]) {
            wlr_scene_node_destroy(&indicator->node);
            return false;
        }
    }
    if (!size_capture_indicator(share, window)) {
        wlr_scene_node_destroy(&indicator->node);
        return false;
    }
    wlr_scene_node_set_position(&indicator->node, window->tree->node.x, window->tree->node.y);
    share->indicator = indicator;
    return true;
}

static int force_stop_capture_client(void *data) {
    struct window_share *share = data;
    wl_event_source_remove(share->stop_timer);
    share->stop_timer = NULL;
    if (share->pid) {
        wlr_log(WLR_ERROR, "Window sharing client did not exit after its grant was revoked");
        kill(-share->pid, SIGKILL);
    }
    return 0;
}

static void set_share_control(struct window_share *share, bool control);

static void stop_capture(struct window_share *share) {
    bool active = share->window != NULL;
    // Release what the remote side holds while the window can still be told.
    set_share_control(share, false);
    share->window = NULL;
    if (share->indicator) {
        wlr_scene_node_destroy(&share->indicator->node);
        share->indicator = NULL;
    }
    window_capture_revoke(share->capture);
    if (active && share->pid) {
        kill(-share->pid, SIGTERM);
        struct wl_event_loop *loop = wl_display_get_event_loop(share->server->display);
        share->stop_timer = wl_event_loop_add_timer(loop, force_stop_capture_client, share);
        if (!share->stop_timer) {
            kill(-share->pid, SIGKILL);
        } else if (wl_event_source_timer_update(share->stop_timer, 3000) != 0) {
            force_stop_capture_client(share);
        }
    }
    if (active) {
        wlr_log(WLR_INFO, "Window sharing stopped");
    }
}

static void capture_ended(void *data) {
    stop_capture(data);
}

static uint32_t monotonic_msec(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)((uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000);
}

// Remote input reaches the shared window only, and only while nothing at the
// computer outranks it: a lock, an exclusive system surface, a window being
// moved, or a grab such as a drag.
static bool share_takes_pointer(struct window_share *share) {
    struct server *server = share->server;
    struct window *window = share->window;
    return share->control && window && window->surface && window->surface->mapped && !server->locked
        && window_visible(window) && !exclusive_layer(server) && !server->grabbed_window
        && !wlr_seat_pointer_has_grab(server->seat);
}

static void remote_pointer_enter(struct window_share *share) {
    struct wlr_seat *seat = share->server->seat;
    if (seat->pointer_state.focused_surface != share->window->surface) {
        wlr_seat_pointer_notify_enter(seat, share->window->surface, share->remote_x, share->remote_y);
    }
}

static void control_pointer_motion(void *data, double sx, double sy) {
    struct window_share *share = data;
    if (!share_takes_pointer(share)) {
        return;
    }
    share->remote_x = sx;
    share->remote_y = sy;
    struct wlr_seat *seat = share->server->seat;
    remote_pointer_enter(share);
    wlr_seat_pointer_notify_motion(seat, monotonic_msec(), sx, sy);
    wlr_seat_pointer_notify_frame(seat);
}

static bool remote_button_held(struct window_share *share, uint32_t button, bool remove) {
    for (size_t i = 0; i < share->remote_button_count; i++) {
        if (share->remote_buttons[i] == button) {
            if (remove) {
                share->remote_buttons[i] = share->remote_buttons[--share->remote_button_count];
            }
            return true;
        }
    }
    return false;
}

static void control_pointer_button(void *data, uint32_t button, bool pressed) {
    struct window_share *share = data;
    struct server *server = share->server;
    if (pressed) {
        const size_t capacity = sizeof(share->remote_buttons) / sizeof(share->remote_buttons[0]);
        if (!share_takes_pointer(share) || remote_button_held(share, button, false)
                || share->remote_button_count == capacity) {
            return;
        }
        if (keyboard_focused_window(server) != share->window) {
            focus_window(server, share->window);
        }
        share->remote_buttons[share->remote_button_count++] = button;
    } else if (!remote_button_held(share, button, true) || !share->window
            || server->seat->pointer_state.focused_surface != share->window->surface) {
        // Nothing to release, or the pointer has since left the window and the
        // seat ended the press for it.
        return;
    }
    remote_pointer_enter(share);
    wlr_seat_pointer_notify_button(server->seat, monotonic_msec(), button,
        pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    wlr_seat_pointer_notify_frame(server->seat);
}

static void control_pointer_axis(void *data, bool horizontal, double notches) {
    struct window_share *share = data;
    if (!share_takes_pointer(share) || !(notches >= -100.0 && notches <= 100.0)) {
        return;
    }
    struct wlr_seat *seat = share->server->seat;
    remote_pointer_enter(share);
    // A wheel notch is 15 surface pixels and 120 high-resolution steps.
    wlr_seat_pointer_notify_axis(seat, monotonic_msec(),
        horizontal ? WL_POINTER_AXIS_HORIZONTAL_SCROLL : WL_POINTER_AXIS_VERTICAL_SCROLL,
        notches * 15.0, (int32_t)(notches * 120.0 + (notches < 0 ? -0.5 : 0.5)), WL_POINTER_AXIS_SOURCE_WHEEL,
        WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
    wlr_seat_pointer_notify_frame(seat);
}

static bool remote_keyboard_focused(struct window_share *share) {
    struct wlr_surface *focus = share->server->seat->keyboard_state.focused_surface;
    return share->window && focus && wlr_surface_get_root_surface(focus) == share->window->surface;
}

static bool remote_key_held(const struct wlr_keyboard *keyboard, uint32_t key) {
    for (size_t i = 0; i < keyboard->num_keycodes; i++) {
        if (keyboard->keycodes[i] == key) {
            return true;
        }
    }
    return false;
}

// Remote keys go straight to the window and never through the compositor's
// shortcuts, so a viewer cannot end, widen or move the share.
static void send_remote_key(struct window_share *share, uint32_t key, bool pressed) {
    struct wlr_seat *seat = share->server->seat;
    const uint32_t time = monotonic_msec();
    const enum wl_keyboard_key_state state = pressed ? WL_KEYBOARD_KEY_STATE_PRESSED
        : WL_KEYBOARD_KEY_STATE_RELEASED;
    wlr_seat_set_keyboard(seat, &share->remote_keyboard);
    struct wlr_keyboard_key_event event = {
        .time_msec = time, .keycode = key, .update_state = true, .state = state,
    };
    wlr_keyboard_notify_key(&share->remote_keyboard, &event);
    wlr_seat_keyboard_notify_key(seat, time, key, state);
    wlr_seat_keyboard_notify_modifiers(seat, &share->remote_keyboard.modifiers);
}

static void control_key(void *data, uint32_t key, bool pressed) {
    struct window_share *share = data;
    struct server *server = share->server;
    if (!share->remote_keyboard_ready || key > 0x2ff) {
        return;
    }
    if (!pressed) {
        if (remote_key_held(&share->remote_keyboard, key) && remote_keyboard_focused(share)) {
            send_remote_key(share, key, false);
        }
        return;
    }
    if (!share->control || !share->window || server->locked || !window_visible(share->window)
            || remote_key_held(&share->remote_keyboard, key)) {
        return;
    }
    if (keyboard_focused_window(server) != share->window) {
        focus_window(server, share->window);
    }
    // An exclusive system surface keeps the keyboard even after focus_window.
    if (remote_keyboard_focused(share)) {
        send_remote_key(share, key, true);
    }
}

static void control_release_all(void *data) {
    struct window_share *share = data;
    struct wlr_seat *seat = share->server->seat;
    const bool pointer_here = share->window && seat->pointer_state.focused_surface == share->window->surface;
    while (share->remote_button_count) {
        const uint32_t button = share->remote_buttons[--share->remote_button_count];
        if (pointer_here) {
            wlr_seat_pointer_notify_button(seat, monotonic_msec(), button, WL_POINTER_BUTTON_STATE_RELEASED);
            wlr_seat_pointer_notify_frame(seat);
        }
    }
    if (!share->remote_keyboard_ready) {
        return;
    }
    const bool keyboard_here = remote_keyboard_focused(share);
    while (share->remote_keyboard.num_keycodes) {
        const uint32_t key = share->remote_keyboard.keycodes[share->remote_keyboard.num_keycodes - 1];
        if (keyboard_here) {
            send_remote_key(share, key, false);
        } else {
            struct wlr_keyboard_key_event event = {
                .time_msec = monotonic_msec(), .keycode = key, .update_state = true,
                .state = WL_KEYBOARD_KEY_STATE_RELEASED,
            };
            wlr_keyboard_notify_key(&share->remote_keyboard, &event);
        }
    }
}

static const struct window_control_ops share_control_ops = {
    .pointer_motion = control_pointer_motion,
    .pointer_button = control_pointer_button,
    .pointer_axis = control_pointer_axis,
    .key = control_key,
    .release_all = control_release_all,
};

static const struct wlr_keyboard_impl remote_keyboard_impl = {
    .name = "windowcast-remote-keyboard",
};

static bool prepare_remote_keyboard(struct window_share *share) {
    if (share->remote_keyboard_ready) {
        return true;
    }
    wlr_keyboard_init(&share->remote_keyboard, &remote_keyboard_impl, "Windowcast remote keyboard");
    struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_keymap *keymap = context
        ? xkb_keymap_new_from_names(context, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
    const bool configured = keymap && wlr_keyboard_set_keymap(&share->remote_keyboard, keymap);
    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
    if (!configured) {
        wlr_keyboard_finish(&share->remote_keyboard);
        return false;
    }
    share->remote_keyboard_ready = true;
    return true;
}

static void set_share_control(struct window_share *share, bool control) {
    if (control && (!share->window || !prepare_remote_keyboard(share))) {
        return;
    }
    if (share->control == control) {
        return;
    }
    // Release first, while input is still allowed to reach the window.
    if (!control) {
        control_release_all(share);
    }
    share->control = control;
    window_capture_set_control(share->capture, control);
    const float *color = control ? control_indicator_color : view_indicator_color;
    for (size_t i = 0; share->indicator && i < sizeof(share->edges) / sizeof(share->edges[0]); i++) {
        wlr_scene_rect_set_color(share->edges[i], color);
    }
    wlr_log(WLR_INFO, "%s", control
        ? "Remote control granted for the shared window; press Super+Shift+C to take it back"
        : "Remote control of the shared window ended");
}

// Super+Shift+C: control is granted only for a window that is already shared,
// and only by the person at the computer.
static void toggle_control(struct server *server) {
    struct window_share *share = share_for_window(server, keyboard_focused_window(server));
    if (!share) {
        wlr_log(WLR_INFO, "Share the focused window with Super+Shift+S before granting control");
        return;
    }
    set_share_control(share, !share->control);
}

static void start_window_share(struct server *server, struct window *target) {
    if (server->locked || !target || !target->handle || !window_capture_capable(target->handle)) {
        wlr_log(WLR_INFO, "Select a supported window in an unlocked session before sharing it");
        return;
    }
    const struct compartment_view *view = target->compartment_view;
    if (view && (view->window != target || view->startup_timer ||
            view->client != wl_resource_get_client(target->surface->resource))) {
        wlr_log(WLR_INFO, "This compartment viewer is not ready for sharing");
        return;
    }
    if (!capture_window_on_output(target)) {
        wlr_log(WLR_INFO, "Move the window onto an enabled output before sharing it");
        return;
    }
    struct window_share *share = NULL;
    for (size_t i = 0; i < server->share_count; i++) {
        if (!server->shares[i].pid && !server->shares[i].window) {
            share = &server->shares[i];
            break;
        }
    }
    if (!share) {
        wlr_log(WLR_INFO, "All window sharing launchers are busy");
        return;
    }
    struct child_process *child = calloc(1, sizeof(*child));
    if (!child) {
        wlr_log(WLR_ERROR, "Could not track the window sharing client");
        return;
    }
    int connection[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, connection) < 0) {
        wlr_log(WLR_ERROR, "Could not open the private capture socket: %s", strerror(errno));
        free(child);
        return;
    }
    if (!window_capture_grant(share->capture, target->handle, connection[0])) {
        close(connection[1]);
        free(child);
        wlr_log(WLR_ERROR, "Could not attach the private capture connection to the selected window");
        return;
    }
    if (!show_capture_indicator(share, target)) {
        close(connection[1]);
        window_capture_revoke(share->capture);
        free(child);
        wlr_log(WLR_ERROR, "Could not show a window sharing indicator");
        return;
    }
    char *command[] = {(char *)share->command, NULL};
    int result = spawn_session_client(&child->pid, command, NULL, NULL,
        connection[0], connection[1], true);
    close(connection[1]);
    if (result) {
        stop_capture(share);
        free(child);
        wlr_log(WLR_ERROR, "Could not start the window capture client: %s", strerror(result));
        return;
    }
    share->window = target;
    share->pid = child->pid;
    child->share = share;
    wl_list_insert(&server->children, &child->link);
    wlr_log(WLR_INFO, "Capture access granted for the selected window; press Super+Shift+S to revoke it");
}

static void toggle_capture(struct server *server) {
    struct window *target = keyboard_focused_window(server);
    struct window_share *share = share_for_window(server, target);
    if (share) {
        stop_capture(share);
        return;
    }
    if ((server->share_count == 1 || server->focused_layer) && any_active_share(server)) {
        stop_all_shares(server);
        return;
    }
    start_window_share(server, target);
}

static struct output *nearest_output(struct server *server, double x, double y, bool usable) {
    struct output *nearest = NULL;
    double shortest = 0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (!output->handle->enabled || !wlr_output_layout_get(server->layout, output->handle)) continue;
        struct wlr_box box = output->usable;
        if (!usable) wlr_output_layout_get_box(server->layout, output->handle, &box);
        if (box.width <= 0 || box.height <= 0) continue;
        if (wlr_box_contains_point(&box, x, y)) return output;
        const double right = (double)box.x + box.width;
        const double bottom = (double)box.y + box.height;
        double dx = 0, dy = 0;
        if (x < box.x) dx = box.x - x;
        else if (x > right) dx = x - right;
        if (y < box.y) dy = box.y - y;
        else if (y > bottom) dy = y - bottom;
        const double distance = dx * dx + dy * dy;
        if (!nearest || distance < shortest) {
            nearest = output;
            shortest = distance;
        }
    }
    return nearest;
}

static struct output *window_output(struct server *server, double x, double y) {
    return nearest_output(server, x, y, false);
}

static bool task_in_scope(const struct window *window) {
    const struct server *server = window->server;
#if WLR_HAS_XWAYLAND
    if (window->xsurface && window->xsurface->skip_taskbar) {
        return false;
    }
#endif
    return server->taskbar && (server->panel_client || headless_host_admitted(server->headless_host)) && !server->locked
        && window_on_current_desktop(window) && window->surface->mapped && !window->skip_taskbar
        && !plasma_shell_is_applet_popup(server->plasma_shell, window->surface);
}

static bool taskbar_can_control(struct window *window) {
    struct server *server = window->server;
    return task_in_scope(window) && (!server->focused_layer || panel_owns_on_demand_focus(server));
}

static void activate_task(struct window *window) {
    restore_window(window);
    focus_window(window->server, window);
}

static void task_activate(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, task_activate);
    const struct wlr_foreign_toplevel_handle_v1_activated_event *event = data;
    if (taskbar_can_control(window) && event->seat == window->server->seat) {
        activate_task(window);
    }
}

static void task_minimize(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, task_minimize);
    const struct wlr_foreign_toplevel_handle_v1_minimized_event *event = data;
    if (!taskbar_can_control(window)) {
        return;
    }
    if (event->minimized) {
        minimize_window(window);
    } else if (window->minimized) {
        activate_task(window);
    }
}

static void task_maximize(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, task_maximize);
    const struct wlr_foreign_toplevel_handle_v1_maximized_event *event = data;
    if (taskbar_can_control(window)) {
        maximize_window(window, event->maximized);
    }
}

static void task_close(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, task_close);
    if (taskbar_can_control(window) && !window->not_closeable) {
        window->ops->request_close(window);
    }
}

static void task_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, task_destroy);
    wl_list_remove(&window->task_activate.link);
    wl_list_remove(&window->task_minimize.link);
    wl_list_remove(&window->task_maximize.link);
    wl_list_remove(&window->task_close.link);
    wl_list_remove(&window->task_destroy.link);
    window->task = NULL;
}

static void drop_taskbar_window(struct window *window) {
    if (window->task) {
        wlr_foreign_toplevel_handle_v1_destroy(window->task);
    }
}

static void sync_taskbar_identity(struct window *window) {
    if (!window->task) {
        return;
    }
    const struct window_identity identity = window->ops->get_identity(window);
    const char *title = identity.title ? identity.title : "";
    const char *app_id = identity.app_id ? identity.app_id : "";
    if (!window->task->title || strcmp(window->task->title, title) != 0) {
        wlr_foreign_toplevel_handle_v1_set_title(window->task, title);
    }
    if (!window->task->app_id || strcmp(window->task->app_id, app_id) != 0) {
        wlr_foreign_toplevel_handle_v1_set_app_id(window->task, app_id);
    }
    launch_session_window_shown(window->server->launch, app_id);
}

static void window_title_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, title_changed);
    sync_taskbar_identity(window);
    decoration_set_title(window->decoration, window->ops->get_identity(window).title);
    // Rules::matchTitle: rules that match on the title are evaluated again when it changes.
    if (window->surface && window->surface->mapped && window_rules_match_titles(&window->server->window_rules)) {
        apply_window_rules(window, false);
    }
}

static void window_app_id_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, app_id_changed);
    sync_taskbar_identity(window);
    decoration_set_app_id(window->decoration, window->ops->get_identity(window).app_id);
    if (window->surface && window->surface->mapped) apply_window_rules(window, false);
}

static void sync_taskbar_output(struct window *window) {
    if (!window->task) {
        return;
    }
    // A fullscreen or maximized window belongs to its new display as
    // soon as we configure it, even while it still has its old buffer.
    const struct wlr_box geometry = window_display_geometry(window);
    struct wlr_foreign_toplevel_handle_v1_output *entry, *next;
    wl_list_for_each_safe(entry, next, &window->task->outputs, link) {
        struct output *output = output_for(window->server, entry->output);
        if (!output || !box_intersects_output(geometry, output)) {
            wlr_foreign_toplevel_handle_v1_output_leave(window->task, entry->output);
        }
    }
    struct output *output;
    wl_list_for_each(output, &window->server->outputs, link) {
        if (!box_intersects_output(geometry, output)) continue;
        bool attached = false;
        wl_list_for_each(entry, &window->task->outputs, link) {
            if (entry->output == output->handle) {
                attached = true;
                break;
            }
        }
        if (!attached) {
            wlr_foreign_toplevel_handle_v1_output_enter(window->task, output->handle);
        }
    }
}

static void position_window(struct window *window, int x, int y) {
    wlr_scene_node_set_position(&window->tree->node, x, y);
    sync_decoration(window);
    if (window->ops->set_position) {
        window->ops->set_position(window, x, y);
    }
    struct window_share *share = share_for_window(window->server, window);
    if (share && share->indicator) {
        wlr_scene_node_set_position(&share->indicator->node, x, y);
        check_capture_output(window->server);
    }
    sync_taskbar_output(window);
}

static void sync_taskbar_window(struct window *window) {
    if (!task_in_scope(window)) {
        drop_taskbar_window(window);
        return;
    }
    if (!window->task) {
        window->task = wlr_foreign_toplevel_handle_v1_create(window->server->taskbar);
        if (!window->task) {
            return;
        }
        listen_wayland(&window->task->events.request_activate, &window->task_activate, task_activate);
        listen_wayland(&window->task->events.request_minimize, &window->task_minimize, task_minimize);
        listen_wayland(&window->task->events.request_maximize, &window->task_maximize, task_maximize);
        listen_wayland(&window->task->events.request_close, &window->task_close, task_close);
        listen_wayland(&window->task->events.destroy, &window->task_destroy, task_destroyed);
        sync_taskbar_identity(window);
    }
    wlr_foreign_toplevel_handle_v1_set_maximized(window->task, window->maximized && !window->fullscreen);
    wlr_foreign_toplevel_handle_v1_set_fullscreen(window->task, window->fullscreen);
    wlr_foreign_toplevel_handle_v1_set_minimized(window->task, window->minimized);
    wlr_foreign_toplevel_handle_v1_set_activated(window->task, window->ops->is_activated(window));
    sync_taskbar_output(window);
}

static void sync_taskbar_windows(struct server *server) {
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        sync_taskbar_window(window);
    }
}

static struct output *usable_window_output(struct server *server, double x, double y) {
    struct output *output = window_output(server, x, y);
    if (output && output->usable.width > 0 && output->usable.height > 0) {
        return output;
    }
    return nearest_output(server, x, y, true);
}

static int display_relative_offset(int position, int origin, int available, int size) {
    const int64_t offset = (int64_t)position - origin;
    const int limit = available - (size > 0 ? size : 1);
    if (offset <= 0 || limit <= 0) return 0;
    return offset < limit ? (int)offset : limit;
}

static void fit_floating_size(struct window *window, struct wlr_box *geometry, struct wlr_box area) {
    const struct window_size_limits limits = window->ops->get_limits(window);
    if (geometry->width > area.width) {
        geometry->width = limits.min_width > area.width ? limits.min_width : area.width;
    }
    if (geometry->height > area.height) {
        geometry->height = limits.min_height > area.height ? limits.min_height : area.height;
    }
}

static void recover_floating_window(struct window *window) {
    struct server *server = window->server;
    struct wlr_scene_node *node = &window->tree->node;
    struct wlr_output *current = wlr_output_layout_output_at(server->layout, node->x, node->y);
    struct output *tracked = output_for(server, current);
    bool stays_on_output = tracked && tracked->handle->enabled &&
        tracked->usable.width > 0 && tracked->usable.height > 0;
    struct output *target = stays_on_output ? tracked
        : usable_window_output(server, node->x, node->y);
    struct wlr_box area;
    if (target) {
        area = target->usable;
    } else {
        // If panels reserve every usable area, keep an existing window on its
        // display and bring a stranded window back into the visible layout.
        if (tracked && tracked->handle->enabled) return;
        target = window_output(server, node->x, node->y);
        if (!target) return;
        wlr_output_layout_get_box(server->layout, target->handle, &area);
    }
    if (area.width <= 0 || area.height <= 0) return;
    int x = area.x, y = area.y;
    if (stays_on_output && wlr_box_contains_point(&area, node->x, node->y)) {
        return;
    }
    const struct wlr_box previous = window_layout_box(window);
    struct wlr_box geometry = previous;
    if (target != tracked) {
        fit_floating_size(window, &geometry, area);
    }
    if (tracked) {
        struct wlr_box origin = area;
        if (!stays_on_output) {
            wlr_output_layout_get_box(server->layout, tracked->handle, &origin);
        }
        x += display_relative_offset(node->x, origin.x, area.width, geometry.width);
        y += display_relative_offset(node->y, origin.y, area.height, geometry.height);
    }
    if (server->grabbed_window == window) {
        finish_window_grab(server);
    }
    window->resize_anchor_edges = WLR_EDGE_NONE;
    position_window(window, x, y);
    if (geometry.width != previous.width || geometry.height != previous.height) {
        window->ops->request_size(window, geometry.width, geometry.height);
    }
}

static bool any_output_blanked(const struct server *server) {
    const struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->dpms_off) {
            return true;
        }
    }
    return false;
}

static void recover_floating_windows(struct server *server) {
    // A blanked display is only asleep. Do not move windows off it.
    if (any_output_blanked(server)) {
        return;
    }
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (!window->maximized && !window->fullscreen && !window->tile_mode && !place_shell_applet_popup(window)) {
            recover_floating_window(window);
        }
    }
}

// KWin's name for a display in kwinrc [Tiling]: its uuid from kwinoutputconfig.json, or else the connector name
// carabiner already reports to KDE's display settings.
static const char *output_tile_uuid(struct output *output) {
    if (!output->tile_uuid[0]) {
        char path[PATH_MAX];
        char *text = kconfig_config_path("kwinoutputconfig.json", path, sizeof(path)) ? kconfig_file_read(path) : NULL;
        if (!custom_tiles_output_uuid(text, output->handle->name, output->tile_uuid, sizeof(output->tile_uuid))) {
            snprintf(output->tile_uuid, sizeof(output->tile_uuid), "%s", output->handle->name);
        }
        free(text);
    }
    return output->tile_uuid;
}

// The custom tile layout of a desktop on a display (TileManager::rootTile), read from kwinrc the first time.
static struct tile_layout *tile_layout_for(struct server *server, unsigned desktop, struct output *output) {
    const char *id = virtual_desktops_id(server->desktops, desktop);
    if (!id || !output) return NULL;
    const char *uuid = output_tile_uuid(output);
    for (size_t i = 0; i < server->tile_layout_count; i++) {
        struct tile_layout *layout = &server->tile_layouts[i];
        if (!strcmp(layout->desktop, id) && !strcmp(layout->output, uuid)) return layout;
    }
    struct tile_layout *grown = realloc(server->tile_layouts, (server->tile_layout_count + 1) * sizeof(*grown));
    if (!grown) return NULL;
    server->tile_layouts = grown;
    struct tile_layout *layout = &grown[server->tile_layout_count++];
    memset(layout, 0, sizeof(*layout));
    snprintf(layout->desktop, sizeof(layout->desktop), "%s", id);
    snprintf(layout->output, sizeof(layout->output), "%s", uuid);
    // TileManager::readSettings: the padding of [Tiling], then of the display's own group.
    char *kwinrc = read_config_text("kwinrc");
    char group[160], value[CUSTOM_TILES_JSON_MAX];
    double padding = CUSTOM_TILES_DEFAULT_PADDING;
    if (kconfig_text_value(kwinrc, "Tiling", "padding", value, sizeof(value))) padding = strtod(value, NULL);
    snprintf(group, sizeof(group), "Tiling][%s][%s", id, uuid);
    if (kconfig_text_value(kwinrc, group, "padding", value, sizeof(value))) padding = strtod(value, NULL);
    if (padding < 0 || padding > 100) padding = CUSTOM_TILES_DEFAULT_PADDING;
    const bool saved = kconfig_text_value(kwinrc, group, "tiles", value, sizeof(value));
    if (!custom_tiles_load(&layout->tiles, saved ? value : NULL, padding)) {
        wlr_log(WLR_INFO, "kwinrc [%s] tiles= does not parse; using KWin's default three columns", group);
    }
    free(kwinrc);
    return layout;
}

// TileManager::saveSettings, for every layout that changed.
static int save_tile_layouts(void *data) {
    struct server *server = data;
    char path[PATH_MAX];
    if (!kconfig_config_path("kwinrc", path, sizeof(path))) return 0;
    char *text = kconfig_file_read(path);
    bool changed = false;
    for (size_t i = 0; i < server->tile_layout_count; i++) {
        struct tile_layout *layout = &server->tile_layouts[i];
        if (!layout->dirty) continue;
        char group[160], json[CUSTOM_TILES_JSON_MAX], padding[32];
        if (!custom_tiles_save(&layout->tiles, json, sizeof(json))) continue;
        snprintf(group, sizeof(group), "Tiling][%s][%s", layout->desktop, layout->output);
        snprintf(padding, sizeof(padding), "%g", layout->tiles.padding);
        char *next = kconfig_text_with_value(text, group, "tiles", json);
        if (next) {
            free(text);
            text = next;
        }
        next = kconfig_text_with_value(text, group, "padding", padding);
        if (next) {
            free(text);
            text = next;
        }
        layout->dirty = false;
        changed = true;
    }
    if (changed && text && !kconfig_file_write(path, text)) wlr_log(WLR_ERROR, "Could not save tile layouts to kwinrc");
    free(text);
    return 0;
}

static void tile_layout_changed(struct server *server, struct tile_layout *layout) {
    layout->dirty = true;
    if (!server->tile_save_timer) {
        server->tile_save_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
            save_tile_layouts, server);
    }
    if (server->tile_save_timer) wl_event_source_timer_update(server->tile_save_timer, 2000);
}

static struct custom_tile_box tile_area(const struct output *output) {
    return (struct custom_tile_box){output->usable.x, output->usable.y, output->usable.width, output->usable.height};
}

static unsigned window_desktop(const struct window *window);
static void keep_tile_on(struct window *window, struct output *target);

// Where a window in a custom tile goes (Tile::windowGeometry). A tile that is gone or became a layout hands
// the window to the tile under its centre, as CustomTile::remove does.
static bool custom_tile_window_area(struct window *window, struct output *output, struct wlr_box *out) {
    struct tile_layout *layout = tile_layout_for(window->server, window_desktop(window), output);
    if (!layout) return false;
    struct custom_tiles *tiles = &layout->tiles;
    if (!custom_tiles_valid(tiles, window->custom_tile) || window->custom_tile == 0
            || custom_tiles_is_layout(tiles, window->custom_tile)) {
        const struct wlr_box box = window_layout_box(window);
        window->custom_tile = custom_tiles_pick(tiles, tile_area(output), box.x + box.width / 2.0,
            box.y + box.height / 2.0);
        if (window->custom_tile < 0) return false;
    }
    const struct custom_tile_box b = custom_tiles_window_box(tiles, window->custom_tile, tile_area(output));
    *out = (struct wlr_box){b.x, b.y, b.width, b.height};
    return true;
}

static void configure_window_on_output(struct window *window, struct output *output) {
    struct wlr_box area = output->usable;
    if (window->fullscreen) {
        wlr_output_layout_get_box(window->server->layout, output->handle, &area);
    }
    if (area.width <= 0 || area.height <= 0) {
        return;
    }
    if (window->tile_mode == TILE_CUSTOM && !window->fullscreen && !window->maximized) {
        if (!custom_tile_window_area(window, output, &area)) return;
    } else if (window->tile_mode && !window->fullscreen && !window->maximized) {
        struct tile_box tile;
        if (!tiling_geometry(window->tile_mode, (struct tile_box){area.x, area.y, area.width, area.height}, &tile)) {
            return;
        }
        area = (struct wlr_box){tile.x, tile.y, tile.width, tile.height};
    }
    struct wlr_box previous = window->configured_area;
    if (previous.x == area.x && previous.y == area.y
            && previous.width == area.width && previous.height == area.height) {
        return;
    }
    window->configured_area = area;
    position_window(window, area.x, area.y);
    window->ops->request_size(window, area.width, area.height);
}

static void update_window_area(struct window *window) {
    struct wlr_scene_node *node = &window->tree->node;
    struct server *server = window->server;
    struct wlr_output *preferred = window->fullscreen && !window->fullscreen_moved && window->ops->fullscreen_output
        ? window->ops->fullscreen_output(window) : NULL;
    struct output *output = output_for(server, preferred);
    if (!output || !output->handle->enabled || !wlr_output_layout_get(server->layout, output->handle)) {
        output = window->fullscreen ? window_output(server, node->x, node->y)
            : usable_window_output(server, node->x, node->y);
    }
    if (output) {
        configure_window_on_output(window, output);
    } else if (window->maximized && !window->fullscreen) {
        struct output *current = output_for(server, wlr_output_layout_output_at(server->layout, node->x, node->y));
        if (current && current->handle->enabled) return;
        // With no usable work area, move a stranded window onto an enabled
        // display without changing its size. Resize it when a work area returns.
        output = window_output(server, node->x, node->y);
        if (output) {
            struct wlr_box bounds;
            wlr_output_layout_get_box(server->layout, output->handle, &bounds);
            if (bounds.width > 0 && bounds.height > 0) {
                window->configured_area = (struct wlr_box){0};
                position_window(window, bounds.x, bounds.y);
            }
        }
    }
}

static bool output_precedes(const struct wlr_output_layout_output *first,
        const struct wlr_output_layout_output *second, bool backwards) {
    if (first->x != second->x) {
        return backwards ? first->x > second->x : first->x < second->x;
    }
    if (first->y != second->y) {
        return backwards ? first->y > second->y : first->y < second->y;
    }
    const int order = strcmp(first->output->name, second->output->name);
    return backwards ? order > 0 : order < 0;
}

static struct output *next_window_display(struct server *server, struct output *current,
        bool backwards, bool fullscreen) {
    const struct wlr_output_layout_output *current_position =
        current ? wlr_output_layout_get(server->layout, current->handle) : NULL;
    const struct wlr_output_layout_output *next = NULL, *wrap = NULL;
    struct output *candidate;
    wl_list_for_each(candidate, &server->outputs, link) {
        if (candidate == current || !candidate->handle->enabled
                || (!fullscreen && (candidate->usable.width <= 0 || candidate->usable.height <= 0))) {
            continue;
        }
        const struct wlr_output_layout_output *position = wlr_output_layout_get(server->layout, candidate->handle);
        if (!position) continue;
        if (!wrap || output_precedes(position, wrap, backwards)) {
            wrap = position;
        }
        if ((!current_position || output_precedes(current_position, position, backwards))
                && (!next || output_precedes(position, next, backwards))) {
            next = position;
        }
    }
    const struct wlr_output_layout_output *target = next ? next : wrap;
    return target ? output_for(server, target->output) : NULL;
}

static void tile_window_on(struct window *window, uint32_t mode, struct output *target);

static void move_window_to_display(struct window *window, bool backwards) {
    struct server *server = window->server;
    const struct wlr_scene_node *node = &window->tree->node;
    struct output *current = window_output(server, node->x, node->y);
    struct output *target = next_window_display(server, current, backwards, window->fullscreen);
    if (!target) return;
    if (server->grabbed_window == window) finish_window_grab(server);
    window->resize_anchor_edges = WLR_EDGE_NONE;
    if (window->tile_mode && !window->fullscreen && !window->maximized) {
        // A tiled window keeps its tile on the other display, as KWin's Window::sendToOutput does.
        keep_tile_on(window, target);
        return;
    }
    const bool has_restore = window->maximized || window->fullscreen;
    struct wlr_box floating = has_restore ? window->restored : window_layout_box(window);
    struct wlr_box area = target->usable;
    if (area.width <= 0 || area.height <= 0) {
        wlr_output_layout_get_box(server->layout, target->handle, &area);
    }
    if (area.width <= 0 || area.height <= 0) return;
    const struct wlr_box previous = floating;
    if (!has_restore) {
        fit_floating_size(window, &floating, area);
    }
    int x = area.x;
    int y = area.y;
    if (current) {
        x += display_relative_offset(floating.x, current->usable.x, area.width, floating.width);
        y += display_relative_offset(floating.y, current->usable.y, area.height, floating.height);
    }
    if (has_restore) {
        window->fullscreen_moved = window->fullscreen;
        window->restored.x = x;
        window->restored.y = y;
        configure_window_on_output(window, target);
    } else {
        position_window(window, x, y);
        if (floating.width != previous.width || floating.height != previous.height) {
            window->ops->request_size(window, floating.width, floating.height);
        }
    }
}

static void restore_floating_window(struct window *window) {
    struct wlr_box restore = window->restored;
    struct server *server = window->server;
    struct output *previous = output_for(server, wlr_output_layout_output_at(server->layout, restore.x, restore.y));
    struct wlr_box area = {0};
    if (previous && previous->handle->enabled && previous->usable.width > 0 && previous->usable.height > 0) {
        area = previous->usable;
    } else {
        struct output *output = usable_window_output(server, window->tree->node.x, window->tree->node.y);
        if (output) {
            area = output->usable;
        } else {
            // With no work area left after panel reservations, use the full
            // enabled display, just as floating-window recovery does.
            output = window_output(server, window->tree->node.x, window->tree->node.y);
            if (output) {
                wlr_output_layout_get_box(server->layout, output->handle, &area);
            }
        }
        if (area.width > 0 && area.height > 0) {
            restore.x = area.x;
            restore.y = area.y;
        }
    }
    if (area.width > 0 && area.height > 0) {
        fit_floating_size(window, &restore, area);
        restore.x = area.x + display_relative_offset(restore.x, area.x, area.width, restore.width);
        restore.y = area.y + display_relative_offset(restore.y, area.y, area.height, restore.height);
    }
    position_window(window, restore.x, restore.y);
    window->ops->request_size(window, restore.width, restore.height);
}

static void remember_floating_window(struct window *window) {
    window->restored = window_layout_box(window);
}

static void maximize_window(struct window *window, bool maximize) {
    if (window->fullscreen) {
        // Fullscreen keeps its current geometry. Remember the state to restore.
        window->maximized = maximize;
        if (window->ops->schedule_configure) {
            window->ops->schedule_configure(window);
        }
        return;
    }
    if (maximize != window->maximized) {
        if (window_visible(window) && window->surface && window->surface->mapped) {
            effects_scene_window_geometry_changing(window->server->effects, window->tree, window_layout_box(window));
        }
        window->resize_anchor_edges = WLR_EDGE_NONE;
        window->maximized = maximize;
        if (maximize) {
            if (window->server->grabbed_window == window) {
                finish_window_grab(window->server);
            }
            if (!window->tile_mode) {
                remember_floating_window(window);
            }
            window->tile_mode = TILE_NONE;
            window->configured_area = (struct wlr_box){0};
            update_window_area(window);
        } else {
            restore_floating_window(window);
        }
    }
    window->ops->set_maximized(window, window->maximized);
    sync_taskbar_window(window);
}

// Quick tiles as KWin sets them (tiling.h): a half or quarter of the display's work area. `target` names the
// display; NULL keeps the one the window is on. TILE_NONE puts a tiled window back where it floated.
static void tile_window_on(struct window *window, uint32_t mode, struct output *target) {
    if (window->fullscreen) {
        return;
    }
    mode = tiling_sanitize(mode);
    if ((window->tile_mode != mode || target) && window_visible(window) && window->surface && window->surface->mapped) {
        effects_scene_window_geometry_changing(window->server->effects, window->tree, window_layout_box(window));
    }
    if (mode == TILE_NONE) {
        if (window->tile_mode) {
            window->tile_mode = TILE_NONE;
            window->configured_area = (struct wlr_box){0};
            restore_floating_window(window);
            sync_taskbar_window(window);
        }
        return;
    }
    if (window->tile_mode == mode && !target) {
        return;
    }
    struct server *server = window->server;
    const struct wlr_box current = window_layout_box(window);
    struct output *output = target ? target
        : usable_window_output(server, current.x + current.width / 2.0, current.y + current.height / 2.0);
    if (!output || output->usable.width <= 0 || output->usable.height <= 0) {
        return;
    }
    if (window->maximized) {
        // Leaving maximize keeps the remembered floating box.
        window->maximized = false;
        window->ops->set_maximized(window, false);
    } else if (!window->tile_mode) {
        // Window::handleQuickTileShortcut: only a window leaving floating stores its box.
        remember_floating_window(window);
    }
    window->tile_mode = mode;
    window->resize_anchor_edges = WLR_EDGE_NONE;
    window->configured_area = (struct wlr_box){0};
    configure_window_on_output(window, output);
    sync_taskbar_window(window);
}

// A custom tile (Window::setQuickTileMode(QuickTileFlag::Custom)): the window fills `tile` of its desktop's
// layout on `output`.
static void tile_window_custom(struct window *window, struct output *output, int tile) {
    if (window->fullscreen || !output || output->usable.width <= 0 || output->usable.height <= 0) return;
    if (window_visible(window) && window->surface && window->surface->mapped) {
        effects_scene_window_geometry_changing(window->server->effects, window->tree, window_layout_box(window));
    }
    if (window->maximized) {
        window->maximized = false;
        window->ops->set_maximized(window, false);
    } else if (!window->tile_mode) {
        remember_floating_window(window);
    }
    window->tile_mode = TILE_CUSTOM;
    window->custom_tile = tile;
    window->resize_anchor_edges = WLR_EDGE_NONE;
    window->configured_area = (struct wlr_box){0};
    configure_window_on_output(window, output);
    sync_taskbar_window(window);
}

// A tiled window going to another display keeps its tile there: the same quick tile, or the same custom tile
// when that layout has it (otherwise the one in the same place).
static void keep_tile_on(struct window *window, struct output *target) {
    if (window->tile_mode != TILE_CUSTOM) {
        tile_window_on(window, window->tile_mode, target);
        return;
    }
    struct tile_layout *layout = tile_layout_for(window->server, window_desktop(window), target);
    if (!layout) return;
    int tile = window->custom_tile;
    if (!custom_tiles_valid(&layout->tiles, tile) || tile == 0 || custom_tiles_is_layout(&layout->tiles, tile)) {
        tile = custom_tiles_pick(&layout->tiles, tile_area(target), target->usable.x + target->usable.width / 2.0,
            target->usable.y + target->usable.height / 2.0);
    }
    if (tile >= 0) tile_window_custom(window, target, tile);
}

// Every window in a custom tile takes its tile's place again, after the layout changed.
static void relayout_custom_tiles(struct server *server) {
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window->tile_mode != TILE_CUSTOM || window->fullscreen || window->maximized) continue;
        const struct wlr_box box = window_layout_box(window);
        struct output *output = usable_window_output(server, box.x + box.width / 2.0, box.y + box.height / 2.0);
        if (!output) continue;
        window->configured_area = (struct wlr_box){0};
        configure_window_on_output(window, output);
    }
}

#define TILING_MAX_DISPLAYS 16

// Meta+Left/Right/Up/Down (KWin's "Window Quick Tile ..." shortcuts): Window::handleQuickTileShortcut through
// tiling_shortcut, including moving to the next display when the window is already on that side.
static void quick_tile_shortcut(struct window *window, uint32_t requested) {
    struct server *server = window->server;
    if (window->fullscreen || !window->surface->mapped) {
        return;
    }
    const struct wlr_box box = window_layout_box(window);
    struct output *output = usable_window_output(server, box.x + box.width / 2.0, box.y + box.height / 2.0);
    if (!output) {
        return;
    }
    struct output *outputs[TILING_MAX_DISPLAYS];
    struct tile_box boxes[TILING_MAX_DISPLAYS];
    size_t count = 0, reference = TILING_MAX_DISPLAYS;
    struct output *candidate;
    wl_list_for_each(candidate, &server->outputs, link) {
        if (count == TILING_MAX_DISPLAYS) break;
        if (!candidate->handle->enabled || candidate->usable.width <= 0 || candidate->usable.height <= 0) continue;
        struct wlr_box bounds;
        wlr_output_layout_get_box(server->layout, candidate->handle, &bounds);
        if (bounds.width <= 0 || bounds.height <= 0) continue;
        if (candidate == output) reference = count;
        outputs[count] = candidate;
        boxes[count++] = (struct tile_box){bounds.x, bounds.y, bounds.width, bounds.height};
    }
    if (reference == TILING_MAX_DISPLAYS) {
        return;
    }
    struct tiling_shortcut_input input = {
        .requested = requested, .current = window->tile_mode == TILE_CUSTOM ? TILE_NONE : window->tile_mode,
        .maximized = window->maximized,
    };
    size_t next[4];
    for (int direction = TILING_WEST; direction <= TILING_SOUTH; direction++) {
        next[direction] = tiling_next_display(boxes, count, reference, direction);
        input.has_display[direction] = next[direction] != reference;
    }
    const struct tiling_shortcut_result result = tiling_shortcut(&input);
    size_t target = reference;
    if (result.move_horizontal) {
        target = next[result.move_horizontal < 0 ? TILING_WEST : TILING_EAST];
    }
    if (result.move_vertical) {
        // As KWin does, the vertical neighbour is looked up from the display already chosen.
        target = tiling_next_display(boxes, count, target, result.move_vertical < 0 ? TILING_NORTH : TILING_SOUTH);
    }
    if (result.mode == window->tile_mode && target == reference) {
        return;
    }
    if (result.mode == TILE_NONE) {
        tile_window_on(window, TILE_NONE, NULL);
    } else {
        tile_window_on(window, result.mode, target == reference ? NULL : outputs[target]);
    }
    wlr_log(WLR_DEBUG, "Quick tile %s on %s", tiling_mode_name(window->tile_mode), outputs[target]->handle->name);
}

static void fullscreen_window(struct window *window, bool fullscreen);

// Meta+Backspace (KWin's "Window Restore", Options::UntileOrRestoreOp): leave fullscreen, else leave the tile,
// else leave maximize; then raise and focus the window.
static void untile_or_restore_window(struct window *window) {
    if (window->fullscreen) {
        fullscreen_window(window, false);
    } else if (window->tile_mode) {
        tile_window_on(window, TILE_NONE, NULL);
    } else if (window->maximized) {
        maximize_window(window, false);
    }
    if (window_visible(window)) {
        focus_window(window->server, window);
    }
}

// Configure the requested startup state before the client allocates its first buffer.
static void configure_unmapped_toplevel(struct window *window) {
    struct server *server = window->server;
    struct wlr_xdg_toplevel *toplevel = window->handle;
    const struct wlr_xdg_toplevel_requested *requested = &toplevel->requested;
    struct wlr_box area = {0};
    struct output *output = usable_window_output(server, server->cursor->x, server->cursor->y);
    if (requested->fullscreen) {
        struct output *preferred = output_for(server, requested->fullscreen_output);
        if (preferred && preferred->handle->enabled) {
            output = preferred;
        } else if (!output) {
            output = window_output(server, server->cursor->x, server->cursor->y);
        }
        if (output) {
            wlr_output_layout_get_box(server->layout, output->handle, &area);
        }
    } else if (requested->maximized && output) {
        area = output->usable;
    }

    wlr_xdg_toplevel_set_fullscreen(toplevel, requested->fullscreen);
    wlr_xdg_toplevel_set_maximized(toplevel, requested->maximized && !requested->fullscreen);
    if (requested->fullscreen) {
        wlr_xdg_toplevel_set_size(toplevel, area.width, area.height);
    } else {
        xdg_window_request_size(window, area.width, area.height);
    }
    if (output && !toplevel->parent && !requested->fullscreen && !requested->maximized) {
        wlr_xdg_toplevel_set_bounds(toplevel, output->usable.width, output->usable.height);
    }
}

static void request_maximize(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, request_maximize);
    if (window->surface->mapped) {
        maximize_window(window, window->handle->requested.maximized);
    } else if (window->handle->base->initialized) {
        configure_unmapped_toplevel(window);
    }
}

static void fullscreen_window(struct window *window, bool fullscreen) {
    struct server *server = window->server;
    if (fullscreen != window->fullscreen) {
        window->resize_anchor_edges = WLR_EDGE_NONE;
        if (fullscreen && server->grabbed_window == window) {
            finish_window_grab(server);
        }
        if (fullscreen && !window->maximized) {
            remember_floating_window(window);
        }
        window->fullscreen = fullscreen;
        window->fullscreen_moved = false;
        window->configured_area = (struct wlr_box){0};
        if (!fullscreen && server->front_fullscreen == window) {
            raise_fullscreen(server, NULL);
        }
        if (fullscreen && !window->maximized &&
                (!window->ops->fullscreen_output || !window->ops->fullscreen_output(window))) {
            // Use the floating window's center when a client did not request
            // an output. Its top-left corner may be on an adjacent monitor.
            const struct wlr_box floating = window->restored;
            struct output *output = window_output(server,
                floating.x + floating.width / 2.0, floating.y + floating.height / 2.0);
            if (output) configure_window_on_output(window, output);
        } else if (fullscreen || window->maximized) {
            update_window_area(window);
        } else {
            restore_floating_window(window);
        }
        if (next_workspace_window(server, &server->mapped_windows) == window) {
            focus_window(server, window);
        }
    } else if (fullscreen) {
        update_window_area(window);
    }
    window->ops->set_maximized(window, window->maximized && !fullscreen);
    window->ops->set_fullscreen(window, fullscreen);
    sync_taskbar_window(window);
}

static void request_fullscreen(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, request_fullscreen);
    if (window->surface->mapped) {
        fullscreen_window(window, window->handle->requested.fullscreen);
    } else if (window->handle->base->initialized) {
        configure_unmapped_toplevel(window);
    }
}

static bool grab_window_now(struct window *window);

static bool begin_window_grab(struct window *window, struct wlr_seat_client *seat, uint32_t serial) {
    struct server *server = window->server;
    struct wlr_surface *origin = server->seat->pointer_state.focused_surface;
    if (server->locked || server->focused_layer || server->grabbed_window
            || window->fullscreen || window->maximized || !window_on_current_desktop(window)
            || !window->surface->mapped || seat->seat != server->seat
            || !origin || wlr_surface_get_root_surface(origin) != window->surface
            || !wlr_seat_validate_pointer_grab_serial(server->seat, origin, serial)) {
        return false;
    }
    return grab_window_now(window);
}

// Starts moving `window` with the pointer. Callers have already checked that this may happen: a client's
// request with a valid serial, or a Meta+drag the compositor took from the physical seat.
static bool grab_window_now(struct window *window) {
    struct server *server = window->server;
    server->grabbed_window = window;
    const bool was_tiled = window->tile_mode != TILE_NONE;
    const struct wlr_box tiled_box = window_layout_box(window);
    window->tile_mode = TILE_NONE;
    window->configured_area = (struct wlr_box){0};
    window->resize_anchor_edges = WLR_EDGE_NONE;
    window->resize_ending = false;
    server->move_offset_x = server->cursor->x - window->tree->node.x;
    server->move_offset_y = server->cursor->y - window->tree->node.y;
    if (was_tiled && tiled_box.width > 0) {
        // Dragging a tiled window away gives it back its old size, held at
        // the same place under the pointer, as in Plasma.
        const double fraction = server->move_offset_x / tiled_box.width;
        restore_floating_window(window);
        const struct wlr_box restored = window->restored;
        if (restored.width > 0) {
            server->move_offset_x = fraction * restored.width;
            if (restored.height > 0 && server->move_offset_y > restored.height) {
                server->move_offset_y = restored.height / 2.0;
            }
        }
    }
    return true;
}

static void request_move(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, request_move);
    const struct wlr_xdg_toplevel_move_event *event = data;
    begin_window_grab(window, event->seat, event->serial);
}

static void show_window_menu(struct server *server, struct window *window, int x, int y);

// An app drawing its own titlebar asks for the window menu on right click (xdg_toplevel.show_window_menu). Like a
// move request, it counts only with a valid serial from this seat's pointer.
static void request_show_window_menu(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, request_show_window_menu);
    const struct wlr_xdg_toplevel_show_window_menu_event *event = data;
    struct server *server = window->server;
    struct wlr_surface *origin = server->seat->pointer_state.focused_surface;
    if (event->seat->seat != server->seat || !origin || wlr_surface_get_root_surface(origin) != window->surface
            || !wlr_seat_validate_pointer_grab_serial(server->seat, origin, event->serial)) {
        return;
    }
    // The request is in surface coordinates; the window's node sits at its geometry's top-left corner.
    const struct wlr_box geometry = window->ops->get_geometry(window);
    show_window_menu(server, window, window->tree->node.x + event->x - geometry.x,
        window->tree->node.y + event->y - geometry.y);
}

static void request_minimize(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, request_minimize);
    minimize_window(window);
}

static bool valid_resize_edges(uint32_t edges) {
    const uint32_t horizontal = WLR_EDGE_LEFT | WLR_EDGE_RIGHT;
    const uint32_t vertical = WLR_EDGE_TOP | WLR_EDGE_BOTTOM;
    return edges && !(edges & ~(horizontal | vertical))
        && (edges & horizontal) != horizontal && (edges & vertical) != vertical;
}

static void start_window_resize(struct window *window, uint32_t edges) {
    struct server *server = window->server;
    server->resize_edges = edges;
    server->resize_origin = window_layout_box(window);
    window->resize_anchor = server->resize_origin;
    window->resize_anchor_edges = window->handle ? edges & (WLR_EDGE_LEFT | WLR_EDGE_TOP) : WLR_EDGE_NONE;
    server->resize_width = server->resize_origin.width;
    server->resize_height = server->resize_origin.height;
}

static void request_resize(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, request_resize);
    const struct wlr_xdg_toplevel_resize_event *event = data;
    if (valid_resize_edges(event->edges) && begin_window_grab(window, event->seat, event->serial)) {
        start_window_resize(window, event->edges);
        wlr_xdg_toplevel_set_resizing(window->handle, true);
    }
}

// KWin's open/close animation skips the shell's own popups (they slide in instead).
static bool window_animation_exempt(struct window *window) {
    int x, y;
    return window->server->locked || (window->handle && window->server->plasma_shell
        && plasma_shell_applet_position(window->server->plasma_shell, window->surface, &x, &y));
}

// Session restore (tracker #1017, K22): what KWin's XdgToplevelWindow keeps of a window and puts back.
// The layout hash says whether the displays are the ones the place was taken on.
static uint32_t session_layout_now(struct server *server) {
    struct session_output outputs[16];
    size_t count = 0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (count == sizeof(outputs) / sizeof(*outputs) || !wlr_output_layout_get(server->layout, output->handle)) {
            continue;
        }
        struct wlr_box bounds;
        wlr_output_layout_get_box(server->layout, output->handle, &bounds);
        outputs[count++] = (struct session_output){
            .name = output->handle->name,
            .x = bounds.x,
            .y = bounds.y,
            .width = bounds.width,
            .height = bounds.height,
            .scale_milli = (int)(output->handle->scale * 1000.0f + 0.5f),
        };
    }
    return session_layout_hash(outputs, count);
}

static bool capture_session_state(struct window *window, struct session_window_state *state) {
    *state = (struct session_window_state){0};
    // The floating box, also while maximized, fullscreen or tiled: `restored` holds it then.
    const bool floating = !window->maximized && !window->fullscreen && !window->tile_mode;
    const struct wlr_box box = floating ? window_layout_box(window) : window->restored;
    state->has_box = box.width > 0 && box.height > 0;
    if (state->has_box) {
        state->x = box.x;
        state->y = box.y;
        state->width = box.width;
        state->height = box.height;
    }
    state->layout = session_layout_now(window->server);
    state->maximized = window->maximized;
    state->fullscreen = window->fullscreen;
    state->minimized = window->minimized;
    state->workspace = window_desktop(window);
    return true;
}

static struct output *restored_output(struct server *server, const struct session_window_state *state) {
    if (state->has_box && state->layout == session_layout_now(server)) {
        struct output *output = usable_window_output(server,
            state->x + state->width / 2.0, state->y + state->height / 2.0);
        if (output) return output;
    }
    return usable_window_output(server, server->cursor->x, server->cursor->y);
}

// Before the first configure: the stored size, or maximize/fullscreen on the display it was on.
// The app's own maximize or fullscreen request wins over the stored state (KWin does the same).
static void configure_restored_toplevel(struct window *window, const struct session_window_state *state) {
    struct wlr_xdg_toplevel *toplevel = window->handle;
    if (toplevel->requested.fullscreen || toplevel->requested.maximized || toplevel->parent) return;
    struct output *output = restored_output(window->server, state);
    if (state->fullscreen && output) {
        struct wlr_box area;
        wlr_output_layout_get_box(window->server->layout, output->handle, &area);
        wlr_xdg_toplevel_set_fullscreen(toplevel, true);
        wlr_xdg_toplevel_set_size(toplevel, area.width, area.height);
    } else if (state->maximized && output) {
        wlr_xdg_toplevel_set_maximized(toplevel, true);
        // Sizes here are outer frames; the client gets what is left inside a server-side decoration.
        xdg_window_request_size(window, output->usable.width, output->usable.height);
    } else if (state->has_box) {
        xdg_window_request_size(window, state->width, state->height);
    }
}

// After map: the place (only on the same displays, and only if some of it is on one), the workspace and
// minimized. KWin applies these in XdgToplevelWindow::initialize().
static void apply_restored_place(struct window *window, const struct session_window_state *state) {
    struct server *server = window->server;
    if (state->has_box && state->layout == session_layout_now(server)) {
        const struct wlr_box saved = {.x = state->x, .y = state->y, .width = state->width, .height = state->height};
        bool on_a_display = false;
        struct output *output;
        wl_list_for_each(output, &server->outputs, link) {
            on_a_display = on_a_display || box_output_overlap(saved, output) > 0;
        }
        if (on_a_display) {
            if (window->maximized || window->fullscreen) {
                window->restored = saved;  // where it goes back to when it stops being maximized
            } else {
                position_window(window, state->x, state->y);
            }
        }
    }
    if (state->minimized && !server->locked) minimize_window(window);
    if (state->workspace < virtual_desktops_count(server->desktops)
            && window->desktops != window_desktops_only(state->workspace)) {
        const bool focused = keyboard_focused_window(server) == window;
        window->desktops = window_desktops_only(state->workspace);
        wlr_scene_node_set_enabled(&window->tree->node, window_visible(window));
        if (focused) {
            set_window_activated(window, false);
            wlr_seat_keyboard_end_grab(server->seat);
            restore_focus(server);
        }
        update_window_suspension(window);
        sync_taskbar_window(window);
    }
}

static void session_owner(void *data, struct wl_client *client, char *out, size_t size) {
    const struct server *server = data;
    for (size_t i = 0; i < MAX_COMPARTMENT_VIEWS; i++) {
        if (client && server->compartment_views[i].client == client) {
            snprintf(out, size, "compartment:%s", server->compartment_views[i].id);
            return;
        }
    }
    snprintf(out, size, "host");
}

static void *session_toplevel(void *data, struct wl_resource *resource) {
    (void)data;
    return wlr_xdg_toplevel_from_resource(resource);
}

static bool session_committed(void *data, void *toplevel) {
    (void)data;
    return ((struct wlr_xdg_toplevel *)toplevel)->base->initialized;
}

static bool session_capture(void *data, void *toplevel, struct session_window_state *state) {
    struct server *server = data;
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window->handle == toplevel) return capture_session_state(window, state);
    }
    return false;
}

// A random id in KWin's format (QUuid::toString: braces, lower-case hex), for getWindowInfo.
static void make_window_uuid(struct window *window) {
    unsigned char bytes[16] = {0};
    const int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        if (read(fd, bytes, sizeof(bytes)) != (ssize_t)sizeof(bytes)) memset(bytes, 0, sizeof(bytes));
        close(fd);
    }
    bytes[6] = (bytes[6] & 0x0f) | 0x40; // version 4
    bytes[8] = (bytes[8] & 0x3f) | 0x80; // variant
    snprintf(window->uuid, sizeof(window->uuid),
        "{%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x}",
        bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7], bytes[8], bytes[9],
        bytes[10], bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]);
}

// Window rules (piece E of tracker #1017): what kwinrulesrc decides for this window, applied when it first maps
// (`initial`) and again when the rules are reloaded, where only Force, ApplyNow and ForceTemporarily act.
// Desktops wait for piece D's desktop ids, no-titlebar for piece I's decorations, opacity for piece F.
static void set_window_desktops(struct window *window, window_desktop_set desktops, bool from_rules);

// Rules::applyDesktops: the listed desktop ids that exist; when none does, every desktop.
static window_desktop_set rule_desktops(struct server *server, const char *ids) {
    window_desktop_set desktops = WINDOW_DESKTOPS_ALL;
    while (ids && *ids) {
        while (*ids == ' ' || *ids == ',') ids++;
        size_t length = strcspn(ids, ",");
        while (length && ids[length - 1] == ' ') length--;
        char id[VIRTUAL_DESKTOP_ID_SIZE];
        if (length && length < sizeof(id)) {
            memcpy(id, ids, length);
            id[length] = '\0';
            const int position = virtual_desktops_find(server->desktops, id);
            if (position >= 0) desktops = window_desktops_add(desktops, (unsigned)position);
        }
        ids += strcspn(ids, ",");
    }
    return desktops;
}

static struct window_rule_subject window_rule_subject_for(const struct window *window,
        const struct window_identity *identity) {
    return (struct window_rule_subject){
        .resource_class = identity->app_id, .resource_name = identity->app_id, .title = identity->title,
        .type_mask = window->handle && window->handle->parent ? WINDOW_TYPE_DIALOG_MASK : WINDOW_TYPE_NORMAL_MASK,
    };
}

// KWin's screen number for a window: the enabled output holding its centre, counted in the order used by the screen
// rule below. -1 when it is on none.
static int window_rule_screen(struct server *server, const struct window *window) {
    const struct wlr_box box = window_layout_box(window);
    const double cx = box.x + box.width / 2.0, cy = box.y + box.height / 2.0;
    int index = 0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (!output->handle->enabled) continue;
        struct wlr_box bounds;
        wlr_output_layout_get_box(server->layout, output->handle, &bounds);
        if (wlr_box_contains_point(&bounds, cx, cy)) return index;
        index++;
    }
    return -1;
}

// Writes kwinrulesrc's new text (taking it) and reads the rules again from it at once.
static void store_window_rules_text(struct server *server, char *text) {
    if (!text) return;
    char path[PATH_MAX];
    if (kconfig_config_path("kwinrulesrc", path, sizeof(path)) && kconfig_file_write(path, text)) {
        struct window_rules rules;
        if (window_rules_parse(text, &rules)) {
            window_rules_free(&server->window_rules);
            server->window_rules = rules;
        }
    } else {
        wlr_log(WLR_ERROR, "Window rules: could not write kwinrulesrc");
    }
    free(text);
}

// Rules::update and RuleBook::discardUsed for a window that moved, resized or is closing (`closing`).
static void remember_window_rules(struct window *window, bool closing) {
    struct server *server = window->server;
    if (server->window_rules.count == 0 || !window->surface || server->locked) return;
    const struct window_identity identity = window->ops->get_identity(window);
    const struct window_rule_subject subject = window_rule_subject_for(window, &identity);
    const struct wlr_box box = window_layout_box(window);
    const bool floating = !window->fullscreen && !window->maximized && !window->tile_mode;
    const struct window_rule_state state = {
        .has_position = floating, .x = box.x, .y = box.y,
        .has_size = floating, .width = box.width, .height = box.height,
        .screen = window_rule_screen(server, window),
        .maximize_horizontal = window->maximized, .maximize_vertical = window->maximized,
        .minimize = window->minimized, .fullscreen = window->fullscreen,
        .above = window->keep_above, .below = window->keep_below,
        .skip_taskbar = window->skip_taskbar, .no_border = window->no_border,
    };
    char *text = read_config_text("kwinrulesrc");
    char *remembered = window_rules_remember(text, &server->window_rules, &subject, &state);
    char *discarded = closing ? window_rules_discard_used(remembered ? remembered : text, &server->window_rules,
        &subject, true) : NULL;
    free(text);
    if (discarded) {
        free(remembered);
        remembered = discarded;
    }
    store_window_rules_text(server, remembered);
}

static void apply_window_rules(struct window *window, bool initial) {
    struct server *server = window->server;
    if (server->window_rules.count == 0) window->desktops_forced = false;
    if (server->window_rules.count == 0 || !window->surface->mapped || server->locked) {
        return;
    }
    const struct window_identity identity = window->ops->get_identity(window);
    const struct window_rule_subject subject = window_rule_subject_for(window, &identity);
    struct window_rules_decision d;
    window_rules_evaluate(&server->window_rules, &subject, initial, &d);
    if (d.screen.set && d.screen.value >= 0 && !window->fullscreen && !window->maximized && !window->tile_mode) {
        // KWin numbers screens in its output order; here, the order displays were connected in.
        int index = 0;
        struct output *output, *target = NULL;
        wl_list_for_each(output, &server->outputs, link) {
            if (!output->handle->enabled) continue;
            if (index++ == d.screen.value) {
                target = output;
                break;
            }
        }
        const struct wlr_box box = window_layout_box(window);
        struct output *current = usable_window_output(server, box.x + box.width / 2.0, box.y + box.height / 2.0);
        if (target && target != current && target->usable.width > 0 && target->usable.height > 0) {
            position_window(window,
                target->usable.x + display_relative_offset(box.x, current ? current->usable.x : box.x,
                    target->usable.width, box.width),
                target->usable.y + display_relative_offset(box.y, current ? current->usable.y : box.y,
                    target->usable.height, box.height));
        }
    }
    if (d.size.set && d.size.x > 0 && d.size.y > 0 && !window->fullscreen && !window->maximized && !window->tile_mode) {
        window->ops->request_size(window, d.size.x, d.size.y);
    }
    if (d.position.set && !window->fullscreen && !window->maximized && !window->tile_mode) {
        position_window(window, d.position.x, d.position.y);
    }
    if (d.maximize_horizontal.set && d.maximize_vertical.set
            && d.maximize_horizontal.value == d.maximize_vertical.value && window->ops->set_maximized
            && window->maximized != d.maximize_horizontal.value) {
        // Lavender maximizes both ways at once; a rule for only one direction is left alone.
        maximize_window(window, d.maximize_horizontal.value);
    }
    if (d.fullscreen.set && window->fullscreen != d.fullscreen.value) {
        fullscreen_window(window, d.fullscreen.value);
    }
    if (d.above.set) {
        set_window_keep_above(window, d.above.value);
    }
    if (d.no_border.set) {
        set_window_no_border(window, d.no_border.value);
    }
    if (d.below.set) {
        set_window_keep_below(window, d.below.value);
    }
    if (d.skip_taskbar.set && window->skip_taskbar != d.skip_taskbar.value) {
        window->skip_taskbar = d.skip_taskbar.value;
        sync_taskbar_window(window);
    }
    if (d.closeable.set) {
        window->not_closeable = !d.closeable.value;
    }
    if (d.minimize.set && d.minimize.value && !window->minimized) {
        minimize_window(window);
    }
    if (d.desktops.set) {
        set_window_desktops(window, rule_desktops(server, d.desktops.ids), true);
    }
    window->desktops_forced = d.desktops.set && d.desktops.force;
    // ApplyNow acts once (RuleBook::discardUsed): the settings this window used become Unused in the file.
    if (window_rules_have_policy(&server->window_rules, WINDOW_RULE_APPLY_NOW)) {
        char *text = read_config_text("kwinrulesrc");
        store_window_rules_text(server, window_rules_discard_used(text, &server->window_rules, &subject, false));
        free(text);
    }
}

static void map_window(struct window *window, struct window *parent_window,
        bool initially_maximized, bool initially_fullscreen) {
    struct wlr_box box;
    struct server *server = window->server;
    // Dialogs open on their parent's desktops; other windows on the current one (Window::setDesktops).
    window->desktops = parent_window ? parent_window->desktops : window_desktops_only(server->workspace);
    window->desktops_forced = false;
    window->minimized = false;
    wlr_scene_node_set_enabled(&window->tree->node, window_visible(window));
    double x = parent_window ? parent_window->tree->node.x : server->cursor->x;
    double y = parent_window ? parent_window->tree->node.y : server->cursor->y;
    struct output *output = usable_window_output(server, x, y);
    if (output) {
        box = output->usable;
    } else {
        // A panel can reserve the last usable area. Keep new windows on a
        // real output even if the overall layout contains empty space.
        output = window_output(server, x, y);
        wlr_output_layout_get_box(server->layout, output ? output->handle : NULL, &box);
    }
    int offset = 24 + (wl_list_length(&server->mapped_windows) % 8) * 24;
    int x_offset = offset < box.width / 4 ? offset : box.width / 4;
    int y_offset = offset < box.height / 4 ? offset : box.height / 4;
    const struct wlr_box geometry = window_layout_box(window);
    position_window(window,
        box.x + display_relative_offset(x_offset, 0, box.width, geometry.width),
        box.y + display_relative_offset(y_offset, 0, box.height, geometry.height));
    // A new top-level window fills the screen only when the shell chose the touch
    // profile (Lilac, as Plasma Mobile does). Lavender's own tablet mode follows
    // KWin on the desktop, which places windows as usual (tracker #1018, 3.6).
    const bool touch_profile = !parent_window && !server->locked && server->form_factor
        && form_factor_profile(server->form_factor) == FORM_FACTOR_PROFILE_TOUCH
        && form_factor_profile_chosen(server->form_factor);
    if (initially_maximized || touch_profile) {
        maximize_window(window, true);
    }
    if (initially_fullscreen) {
        fullscreen_window(window, true);
    }
    if (window_visible(window)) {
        focus_window(server, window);
        if (!window_animation_exempt(window)) {
            effects_scene_window_opened(server->effects, window->tree, window_layout_box(window));
        }
    } else {
        wl_list_insert(&server->mapped_windows, &window->mapped_link);
    }
    update_window_suspension(window);
    if (!window->uuid[0]) make_window_uuid(window);
    apply_window_rules(window, true);
}

/* Convert the shell's logical desktop coordinates to a placement that fits
 * the named layout. Do not apply an output pixel scale a second time. */
static bool place_shell_applet_popup(struct window *window) {
    struct server *server = window->server;
    int x, y;
    if (!window->handle || !window->surface->mapped || server->locked
            || !plasma_shell_applet_position(server->plasma_shell, window->surface, &x, &y)) {
        return false;
    }
    struct output *output = window_output(server, x, y);
    if (!output || !output->handle->enabled) return false;
    struct wlr_box bounds;
    wlr_output_layout_get_box(server->layout, output->handle, &bounds);
    if (bounds.width <= 0 || bounds.height <= 0) return false;
    const struct wlr_box geometry = window_layout_box(window);
    position_window(window,
        bounds.x + display_relative_offset(x, bounds.x, bounds.width, geometry.width),
        bounds.y + display_relative_offset(y, bounds.y, bounds.height, geometry.height));
    return true;
}

static void shell_surface_changed(void *data, const struct wlr_surface *surface) {
    struct server *server = data;
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window->surface != surface) continue;
        place_shell_applet_popup(window);
        sync_taskbar_window(window);
        break;
    }
}

static void finish_compartment_start(struct compartment_view *view, const char *reply) {
    if (view->startup_timer) {
        wl_event_source_remove(view->startup_timer);
        view->startup_timer = NULL;
    }
    if (view->requester_size) {
        if (view->server->compartment_socket >= 0) {
            sendto(view->server->compartment_socket, reply, strlen(reply), MSG_DONTWAIT,
                (struct sockaddr *)&view->requester, view->requester_size);
        }
        view->requester_size = 0;
    }
}

static void xdg_window_map(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, map);
    struct wlr_xdg_toplevel *parent = window->handle->parent;
    struct wlr_scene_tree *parent_contents = parent ? parent->base->data : NULL;
    const struct focus_target *target = parent_contents ? parent_contents->node.parent->node.data : NULL;
    bool maximized = window->handle->requested.maximized, fullscreen = window->handle->requested.fullscreen;
    struct session_window_state restored;
    const bool restoring = session_management_take_restored(window->server->session_management,
        window->handle, &restored);
    if (restoring && !maximized && !fullscreen) {
        maximized = restored.maximized;
        fullscreen = restored.fullscreen;
    }
    map_window(window, target ? target->window : NULL, maximized, fullscreen);
    if (restoring) apply_restored_place(window, &restored);
    place_shell_applet_popup(window);
    struct compartment_view *view = window->compartment_view;
    if (view && view->startup_timer) {
        const bool locked = window->server->locked;
        finish_compartment_start(view, locked ? "locked" : "accepted");
        if (locked && view->pid > 0) kill(-view->pid, SIGKILL);
    }
}

static void unmap_window(struct window *window) {
    struct server *server = window->server;
    // Before anything below clears its state: Remember settings take the window as it was, and ForceTemporarily
    // settings end with it (tracker #1040, item 02).
    remember_window_rules(window, true);
    if (server->keyboard_window == window) server->keyboard_window = NULL;
    window->keyboard_restore = window->keyboard_applied = (struct wlr_box){0};
    if (window_visible(window) && !window_animation_exempt(window)) {
        effects_scene_window_closing(server->effects, window->tree, window_layout_box(window));
    }
    cancel_switcher_for_window(window);
    forget_decoration_pointer(window);
    overview_forget(window->server->overview, window);
    struct window_share *share = share_for_window(server, window);
    if (share) {
        stop_capture(share);
    }
    if (server->grabbed_window == window) {
        finish_window_grab(server);
    }
    if (server->focus_pending == window) server->focus_pending = NULL;
    if (server->window_menu_window == window) window_menu_hide(server);
    if (server->raise_pending == window) server->raise_pending = NULL;
    window->tile_mode = TILE_NONE;
    window->keep_above = window->keep_below = false;
    window->skip_taskbar = window->not_closeable = false;
    window->uuid[0] = '\0';
    bool active = next_workspace_window(server, &server->mapped_windows) == window;
    drop_taskbar_window(window);
    wl_list_remove(&window->mapped_link);
    wl_list_init(&window->mapped_link);
    window->maximized = false;
    window->fullscreen = false;
    window->fullscreen_moved = false;
    window->resize_anchor_edges = WLR_EDGE_NONE;
    if (server->front_fullscreen == window) {
        raise_fullscreen(server, NULL);
    }
    if (active && !server->focused_layer && !server->locked) {
        wlr_seat_keyboard_end_grab(server->seat);
        restore_focus(server);
    }
}

static void xdg_window_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, unmap);
    unmap_window(window);
}

static int layout_coordinate(double coordinate);

static void window_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, commit);
    struct window_share *share = share_for_window(window->server, window);
    if (share && share->indicator && !size_capture_indicator(share, window)) {
        stop_capture(share);
    }
    if (window->handle->base->initial_commit) {
        adopt_kde_decoration(window);
        wlr_xdg_toplevel_set_wm_capabilities(window->handle,
            WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE | WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN
                | WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE);
        struct session_window_state restored;
        const bool restoring = session_management_initial_commit(window->server->session_management,
            window->handle, &restored);
        configure_unmapped_toplevel(window);
        if (restoring) configure_restored_toplevel(window, &restored);
    }
    if (window->resize_anchor_edges && window->surface->mapped) {
        const struct wlr_box anchor = window->resize_anchor;
        const struct wlr_box geometry = window->ops->get_geometry(window);
        struct wlr_scene_node *node = &window->tree->node;
        position_window(window,
            window->resize_anchor_edges & WLR_EDGE_LEFT
                ? layout_coordinate((double)anchor.x + anchor.width - geometry.width) : node->x,
            window->resize_anchor_edges & WLR_EDGE_TOP
                ? layout_coordinate((double)anchor.y + anchor.height - geometry.height) : node->y);
        // A client may skip the final resize configure in favor of a newer one.
        uint32_t serial = window->handle->base->current.configure_serial;
        if (window->resize_ending && serial - window->resize_final_serial < UINT32_MAX / 2u) {
            window->resize_anchor_edges = WLR_EDGE_NONE;
        }
    }
    if (share && share->window) {
        check_capture_output(window->server);
    }
    sync_decoration(window);
    sync_taskbar_output(window);
    if (window->surface->mapped) {
        effects_scene_window_committed(window->server->effects, window->tree, window_layout_box(window));
    }
}

static void window_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, destroy);
    if (window->server->keyboard_window == window) window->server->keyboard_window = NULL;
    cancel_switcher_for_window(window);
    keyboard_layouts_window_gone(window->server->keyboard_layouts, window);
    overview_forget(window->server->overview, window);
    struct window_share *share = share_for_window(window->server, window);
    if (share) {
        stop_capture(share);
    }
    if (window->compartment_view) {
        window->compartment_view->window = NULL;
    }
    forget_decoration_pointer(window);
    decoration_destroy(window->decoration);
    window->decoration = NULL;
    drop_taskbar_window(window);
    if (window->server->grabbed_window == window) {
        window->server->grabbed_window = NULL;
        window->server->resize_edges = WLR_EDGE_NONE;
    }
    if (window->server->front_fullscreen == window) {
        raise_fullscreen(window->server, NULL);
    }
    window->handle->base->data = NULL;
    wl_list_remove(&window->mapped_link);
    wl_list_remove(&window->map.link);
    wl_list_remove(&window->unmap.link);
    wl_list_remove(&window->commit.link);
    wl_list_remove(&window->destroy.link);
    wl_list_remove(&window->request_maximize.link);
    wl_list_remove(&window->request_fullscreen.link);
    wl_list_remove(&window->request_move.link);
    wl_list_remove(&window->request_resize.link);
    wl_list_remove(&window->request_minimize.link);
    wl_list_remove(&window->request_show_window_menu.link);
    wl_list_remove(&window->title_changed.link);
    wl_list_remove(&window->app_id_changed.link);
    wlr_scene_node_destroy(&window->tree->node);
    free(window);
}

// --- Server-side decorations (decoration.h, tracker #1017 K21) --------------------------------------------------
// As KWin: server-side when a decoration plug-in is loaded and the client didn't ask for client-side; a window
// that asked through neither protocol draws its own.

static struct window *window_for_xdg_toplevel(struct wlr_xdg_toplevel *toplevel) {
    struct wlr_scene_tree *contents = toplevel && toplevel->base ? toplevel->base->data : NULL;
    if (!contents || !contents->node.parent) return NULL;
    const struct focus_target *target = contents->node.parent->node.data;
    return target ? target->window : NULL;
}

static struct decoration_extents frame_extents(const struct window *window) {
    if (!window->decoration || window->fullscreen) return (struct decoration_extents){0};
    return decoration_extents(window->decoration);
}

// The client surface sits inside the frame, the left and top borders in from the window's corner.
static void place_window_contents(struct window *window) {
    struct wlr_scene_tree *contents = window->handle ? window->handle->base->data : NULL;
#if WLR_HAS_XWAYLAND
    if (window->xsurface) contents = window->xwayland_contents;
#endif
    if (!contents) return;
    const struct decoration_extents extents = frame_extents(window);
    wlr_scene_node_set_position(&contents->node, extents.left, extents.top);
}

// Whether the window asked for, and gets, a server-side decoration (it may still have none: no_border).
static bool window_server_side(const struct window *window) {
    if (!window->decoration || !decoration_manager_ready(window->server->decorations)) return false;
#if WLR_HAS_XWAYLAND
    if (window->xsurface) {
        // As KWin for X11: a frame unless _MOTIF_WM_HINTS asks for none, for normal windows and dialogs only.
        const struct wlr_xwayland_surface *x = window->xsurface;
        if (x->override_redirect || x->decorations != WLR_XWAYLAND_SURFACE_DECORATIONS_ALL) return false;
        static const enum wlr_xwayland_net_wm_window_type undecorated[] = {
            WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DESKTOP, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DOCK,
            WLR_XWAYLAND_NET_WM_WINDOW_TYPE_TOOLBAR, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_MENU,
            WLR_XWAYLAND_NET_WM_WINDOW_TYPE_SPLASH, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DROPDOWN_MENU,
            WLR_XWAYLAND_NET_WM_WINDOW_TYPE_POPUP_MENU, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_TOOLTIP,
            WLR_XWAYLAND_NET_WM_WINDOW_TYPE_NOTIFICATION, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_COMBO,
            WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DND,
        };
        for (size_t i = 0; i < sizeof(undecorated) / sizeof(undecorated[0]); i++) {
            if (wlr_xwayland_surface_has_window_type(x, undecorated[i])) return false;
        }
        return true;
    }
#endif
    if (window->xdg_decoration) {
        return window->xdg_decoration->handle->requested_mode != WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
    }
    return window->kde_decoration && window->kde_decoration->handle->mode == WLR_SERVER_DECORATION_MANAGER_MODE_SERVER;
}

static void update_window_decoration(struct window *window) {
    if (!window->decoration) return;
    decoration_set_wanted(window->decoration, window_server_side(window) && !window->no_border);
}

// KWin's noBorder: a server-side window without its frame (the client still doesn't draw one).
static void set_window_no_border(struct window *window, bool no_border) {
    if (window->no_border == no_border) return;
    window->no_border = no_border;
    update_window_decoration(window);
}

static void choose_decoration_mode(struct window_decoration *decoration) {
    struct window *window = window_for_xdg_toplevel(decoration->handle->toplevel);
    if (window) {
        window->xdg_decoration = decoration;
        update_window_decoration(window);
    }
    if (decoration->handle->toplevel->base->initialized) {
        const bool server_side = window && window_server_side(window);
        wlr_xdg_toplevel_decoration_v1_set_mode(decoration->handle, server_side
            ? WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE : WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
    }
}

static void xdg_decoration_request_mode(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_decoration *decoration = wl_container_of(listener, decoration, request_mode);
    choose_decoration_mode(decoration);
}

static void xdg_decoration_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_decoration *decoration = wl_container_of(listener, decoration, commit);
    if (decoration->handle->toplevel->base->initial_commit) {
        choose_decoration_mode(decoration);
    }
}

static void xdg_decoration_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_decoration *decoration = wl_container_of(listener, decoration, destroy);
    struct window *window = window_for_xdg_toplevel(decoration->handle->toplevel);
    if (window && window->xdg_decoration == decoration) {
        window->xdg_decoration = NULL;
        update_window_decoration(window);
    }
    wl_list_remove(&decoration->request_mode.link);
    wl_list_remove(&decoration->commit.link);
    wl_list_remove(&decoration->destroy.link);
    wl_list_remove(&decoration->link);
    free(decoration);
}

static void new_decoration(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_decoration);
    struct wlr_xdg_toplevel_decoration_v1 *handle = data;
    struct window_decoration *decoration = calloc(1, sizeof(*decoration));
    if (!decoration) {
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    decoration->server = server;
    decoration->handle = handle;
    wl_list_insert(&server->xdg_decorations, &decoration->link);
    listen_wayland(&handle->events.request_mode, &decoration->request_mode, xdg_decoration_request_mode);
    listen_wayland(&handle->toplevel->base->surface->events.commit, &decoration->commit, xdg_decoration_commit);
    listen_wayland(&handle->events.destroy, &decoration->destroy, xdg_decoration_destroy);
    choose_decoration_mode(decoration);
}

static struct window *window_for_kde_decoration(const struct kde_decoration *decoration) {
    struct wlr_xdg_toplevel *toplevel = decoration->handle->surface
        ? wlr_xdg_toplevel_try_from_wlr_surface(decoration->handle->surface) : NULL;
    return toplevel ? window_for_xdg_toplevel(toplevel) : NULL;
}

static void kde_decoration_mode(struct wl_listener *listener, void *data) {
    (void)data;
    struct kde_decoration *decoration = wl_container_of(listener, decoration, mode);
    struct window *window = window_for_kde_decoration(decoration);
    if (window) {
        window->kde_decoration = decoration;
        update_window_decoration(window);
    }
}

static void kde_decoration_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct kde_decoration *decoration = wl_container_of(listener, decoration, destroy);
    struct window *window = window_for_kde_decoration(decoration);
    if (window && window->kde_decoration == decoration) {
        window->kde_decoration = NULL;
        update_window_decoration(window);
    }
    wl_list_remove(&decoration->mode.link);
    wl_list_remove(&decoration->destroy.link);
    free(decoration);
}

static void new_kde_decoration(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_kde_decoration);
    struct wlr_server_decoration *handle = data;
    struct kde_decoration *decoration = calloc(1, sizeof(*decoration));
    if (!decoration) return;
    decoration->server = server;
    decoration->handle = handle;
    handle->data = decoration;
    listen_wayland(&handle->events.mode, &decoration->mode, kde_decoration_mode);
    listen_wayland(&handle->events.destroy, &decoration->destroy, kde_decoration_destroy);
    kde_decoration_mode(&decoration->mode, NULL);
}

// A KDE decoration made before the surface became a toplevel finds its window at the first commit.
static void adopt_kde_decoration(struct window *window) {
    struct server *server = window->server;
    if (window->kde_decoration || !server->kde_decorations) return;
    struct wlr_server_decoration *handle;
    wl_list_for_each(handle, &server->kde_decorations->decorations, link) {
        if (handle->surface == window->surface && handle->data) {
            window->kde_decoration = handle->data;
            update_window_decoration(window);
            return;
        }
    }
}

// The decoration plug-in came or went: every window chooses again.
static void decorations_ready_changed(void *data, bool ready) {
    struct server *server = data;
    if (server->kde_decorations) {
        wlr_server_decoration_manager_set_default_mode(server->kde_decorations,
            ready ? WLR_SERVER_DECORATION_MANAGER_MODE_SERVER : WLR_SERVER_DECORATION_MANAGER_MODE_CLIENT);
    }
    struct window_decoration *decoration;
    wl_list_for_each(decoration, &server->xdg_decorations, link) {
        choose_decoration_mode(decoration);
    }
    if (server->kde_decorations) {
        struct wlr_server_decoration *handle;
        wl_list_for_each(handle, &server->kde_decorations->decorations, link) {
            if (handle->data) kde_decoration_mode(&((struct kde_decoration *)handle->data)->mode, NULL);
        }
    }
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (!window->handle) update_window_decoration(window);
    }
}

// The screen edges a quick-tiled window touches (DecoratedWindowImpl::adjacentScreenEdges: the tile's anchors).
static uint32_t tile_adjacent_edges(uint32_t mode) {
    if (mode == TILE_NONE || mode == TILE_CUSTOM) return WLR_EDGE_NONE;
    uint32_t edges = 0;
    // A half touches three edges, a quarter two: the sides it names, and the full length of the other axis.
    if (mode & TILE_LEFT) edges |= WLR_EDGE_LEFT;
    if (mode & TILE_RIGHT) edges |= WLR_EDGE_RIGHT;
    if (mode & TILE_TOP) edges |= WLR_EDGE_TOP;
    if (mode & TILE_BOTTOM) edges |= WLR_EDGE_BOTTOM;
    if (!(mode & TILE_VERTICAL)) edges |= WLR_EDGE_TOP | WLR_EDGE_BOTTOM;
    if (!(mode & TILE_HORIZONTAL)) edges |= WLR_EDGE_LEFT | WLR_EDGE_RIGHT;
    return edges;
}

// What the decoration shows comes from the window's own state.
static void sync_decoration(struct window *window) {
    if (!window->decoration) return;
    place_window_contents(window);
    const struct decoration_extents extents = frame_extents(window);
    struct wlr_box geometry = window->ops->get_geometry(window);
    geometry.width -= extents.left + extents.right;
    geometry.height -= extents.top + extents.bottom;
    const struct window_size_limits limits = window->ops->get_limits(window);
    const bool fixed = limits.min_width > 0 && limits.min_width == limits.max_width
        && limits.min_height > 0 && limits.min_height == limits.max_height;
    float scale = 1.0f;
    const struct wlr_box frame = window_layout_box(window);
    struct output *output = window_output(window->server, frame.x + frame.width / 2.0, frame.y + frame.height / 2.0);
    if (output && output->handle) scale = output->handle->scale;
    const struct decoration_state state = {
        .width = geometry.width,
        .height = geometry.height,
        .scale = scale,
        .active = window->ops->is_activated(window),
        // Lavender maximizes both ways today; piece E's one-way maximize sets these two apart.
        .maximized_horizontal = window->maximized,
        .maximized_vertical = window->maximized,
        .fullscreen = window->fullscreen,
        .closeable = !window->not_closeable,
        .maximizable = !fixed,
        .minimizable = true,
        .movable = true,
        .resizable = !fixed,
        .modal = false,
        .keep_above = window->keep_above,
        .keep_below = window->keep_below,
        .adjacent_edges = tile_adjacent_edges(window->tile_mode),
    };
    decoration_set_state(window->decoration, &state);
}

// The borders changed (a new theme, or Breeze dropping its side borders when maximised): the client gets the
// space that is left inside the same outer frame, as KWin keeps the frame geometry.
static void decoration_window_extents_changed(void *data) {
    struct window *window = data;
    place_window_contents(window);
    if (window->fullscreen) return;
#if WLR_HAS_XWAYLAND
    if (window->xsurface) {
        // X11: the client moves in by the borders; a maximised or tiled frame keeps its area.
        if (!window->tree || !window->surface || !window->surface->mapped) return;
        const struct wlr_box area = window->configured_area;
        const struct decoration_extents e = frame_extents(window);
        if (area.width > 0 && area.height > 0) {
            configure_xwayland(window, window->tree->node.x + e.left, window->tree->node.y + e.top,
                area.width - e.left - e.right, area.height - e.top - e.bottom);
        } else {
            configure_xwayland(window, window->tree->node.x + e.left, window->tree->node.y + e.top,
                window->xsurface->width, window->xsurface->height);
        }
        return;
    }
#endif
    if (!window->handle->base->initialized) return;
    if (window->frame_request_width > 0 || window->frame_request_height > 0) {
        xdg_window_request_size(window, window->frame_request_width, window->frame_request_height);
    }
}

static bool window_fixed_size(const struct window *window) {
    const struct window_size_limits limits = window->ops->get_limits(window);
    return limits.min_width > 0 && limits.min_width == limits.max_width
        && limits.min_height > 0 && limits.min_height == limits.max_height;
}

static void decoration_window_request(void *data, enum decoration_request request, uint32_t buttons,
        int x, int y, int width, int height) {
    (void)buttons, (void)x, (void)y, (void)width, (void)height;
    struct window *window = data;
    if (window->server->locked) return;
    switch (request) {
    case DECORATION_REQUEST_CLOSE:
        window->ops->request_close(window);
        break;
    case DECORATION_REQUEST_MINIMIZE:
        minimize_window(window);
        break;
    case DECORATION_REQUEST_TOGGLE_MAXIMIZE: {
        // KWin's maximise button: kwinrc MaximizeButton{Left,Middle,Right}ClickCommand (Qt button bits 1, 4, 2).
        const int index = buttons & 0x4 ? 1 : buttons & 0x2 ? 2 : 0;
        if (!window_fixed_size(window)) {
            run_window_operation(window, window->server->window_options.maximize_button[index]);
        }
        break;
    }
    case DECORATION_REQUEST_SHOW_WINDOW_MENU: {
        // DecoratedWindowImpl::requestShowWindowMenu: the menu under the button that asked.
        int frame_x = 0, frame_y = 0;
        wlr_scene_node_coords(&window->tree->node, &frame_x, &frame_y);
        show_window_menu(window->server, window, frame_x + x, frame_y + y + height);
        if (window->server->window_menu_open) cancel_decoration_press(window->server);
        break;
    }
    case DECORATION_REQUEST_TOGGLE_KEEP_ABOVE:
        set_window_keep_above(window, !window->keep_above);
        break;
    case DECORATION_REQUEST_TOGGLE_KEEP_BELOW:
        set_window_keep_below(window, !window->keep_below);
        break;
    default:
        // The window menu, on all desktops and the others come with #1017 pieces D and E.
        wlr_log(WLR_DEBUG, "Decorations: request %d isn't available yet", (int)request);
        break;
    }
}

// Window::processDecorationButtonPress's double click: the titlebar's TitlebarDoubleClickCommand. KWin's
// DoubleClickBorderToMaximize maximises one way, which waits for one-way maximise (#1017 piece E).
static void decoration_window_double_click(void *data, uint32_t section) {
    struct window *window = data;
    if (window->server->locked || section != DECORATION_SECTION_TITLEBAR) return;
    run_window_operation(window, window->server->window_options.titlebar_double_click);
}

// The titlebar mouse command for a press the decoration didn't take ([MouseBindings] CommandActiveTitlebar1-3,
// CommandInactiveTitlebar1-3). KWin starts no delayed move after the window menu or a minimise.
static bool decoration_window_press_command(void *data, uint32_t button) {
    struct window *window = data;
    struct server *server = window->server;
    if (server->locked || button >= WINDOW_BUTTON_COUNT) return true;
    const enum window_mouse_command command = window->decoration_press_active
        ? server->window_options.command_active_titlebar[button]
        : server->window_options.command_inactive_titlebar[button];
    run_mouse_command(server, window, command);
    if (server->window_menu_open) cancel_decoration_press(server);
    return server->grabbed_window == window || command == WINDOW_MOUSE_OPERATIONS_MENU
        || command == WINDOW_MOUSE_MINIMIZE;
}

// A press on the titlebar or an edge was dragged past the drag distance (Window::processDecorationMove).
static void decoration_window_begin_grab(void *data, uint32_t edges) {
    struct window *window = data;
    struct server *server = window->server;
    if (server->grabbed_window || server->locked || server->focused_layer || window->fullscreen
            || !window_on_current_desktop(window) || !window->surface->mapped) {
        return;
    }
    if (edges) {
        if (window->maximized || window_fixed_size(window) || !grab_window_now(window)) return;
        start_window_resize(window, edges);
        if (window->handle) wlr_xdg_toplevel_set_resizing(window->handle, true);
        return;
    }
    if (window->maximized) {
        // As KWin does by default: dragging a maximised window's titlebar restores it under the pointer.
        const struct wlr_box frame = window_layout_box(window);
        const double fraction = frame.width > 0 ? (server->cursor->x - frame.x) / frame.width : 0.5;
        const double offset_y = server->cursor->y - frame.y;
        maximize_window(window, false);
        const int width = window->restored.width > 0 ? window->restored.width : frame.width;
        position_window(window, layout_coordinate(server->cursor->x - fraction * width),
            layout_coordinate(server->cursor->y - offset_y));
    }
    grab_window_now(window);
}

static void decoration_window_cursor(void *data, const char *name) {
    struct window *window = data;
    struct server *server = window->server;
    if (server->decoration_pointer_window == window && !server->grabbed_window) {
        wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, name);
    }
}

// For a button's tooltip: the pointer, the cursor's size and the display it is on.
static bool decoration_pointer_place(void *data, double *x, double *y, int *cursor_size, struct decoration_box *screen) {
    struct server *server = data;
    *x = server->cursor->x;
    *y = server->cursor->y;
    *cursor_size = server->cursor_choice.size > 0 ? server->cursor_choice.size : 24;
    struct wlr_output *output = wlr_output_layout_output_at(server->layout, *x, *y);
    if (!output) return false;
    struct wlr_box box;
    wlr_output_layout_get_box(server->layout, output, &box);
    *screen = (struct decoration_box){box.x, box.y, box.width, box.height};
    return true;
}

// The window whose decoration frame is at lx, ly (shadows take no input), and the point in frame coordinates.
static struct window *decoration_at(struct server *server, double lx, double ly, double *fx, double *fy) {
    if (server->locked) return NULL;
    struct wlr_scene_node *node = NULL;
    double sx, sy;
    for (int layer = OVERLAY; layer >= BACKGROUND && !node; layer--) {
        node = wlr_scene_node_at(&server->layers[layer]->node, lx, ly, &sx, &sy);
    }
    if (!node) return NULL;
    struct wlr_scene_tree *tree = node->parent;
    while (tree && !tree->node.data) {
        tree = tree->node.parent;
    }
    const struct focus_target *target = tree ? tree->node.data : NULL;
    struct window *window = target ? target->window : NULL;
    int x, y;
    if (!window || !window->decoration || !decoration_owns_node(window->decoration, node)
            || !wlr_scene_node_coords(&window->tree->node, &x, &y)) {
        return NULL;
    }
    *fx = lx - x;
    *fy = ly - y;
    return window;
}

static uint32_t seat_modifiers(struct server *server) {
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
    return keyboard ? wlr_keyboard_get_modifiers(keyboard) : 0;
}

// A menu took the pointer in the middle of a press on a frame; its release won't come here.
static void cancel_decoration_press(struct server *server) {
    struct window *window = server->decoration_press_window;
    if (!window) return;
    server->decoration_press_window = NULL;
    server->decoration_buttons = 0;
    decoration_pointer_cancel(window->decoration);
}

static void forget_decoration_pointer(struct window *window) {
    struct server *server = window->server;
    if (server->decoration_pointer_window == window) server->decoration_pointer_window = NULL;
    if (server->decoration_press_window == window) {
        server->decoration_press_window = NULL;
        server->decoration_buttons = 0;
    }
}

// Pointer motion over a decoration frame goes to the decoration, not to a client (DecorationEventFilter).
// While a button pressed on a frame is held, the frame keeps the pointer, as Qt's implicit grab.
static bool pointer_on_decoration(struct server *server, uint32_t time) {
    if (wlr_seat_pointer_has_grab(server->seat)) return false;
    double fx = 0, fy = 0;
    struct window *window = server->decoration_press_window;
    if (window) {
        int x, y;
        if (wlr_scene_node_coords(&window->tree->node, &x, &y)) {
            fx = server->cursor->x - x;
            fy = server->cursor->y - y;
        }
    } else {
        window = decoration_at(server, server->cursor->x, server->cursor->y, &fx, &fy);
    }
    if (server->decoration_pointer_window && server->decoration_pointer_window != window) {
        decoration_pointer_leave(server->decoration_pointer_window->decoration);
        server->decoration_pointer_window = NULL;
    }
    if (!window) return false;
    server->decoration_pointer_window = window;
    wlr_seat_pointer_notify_clear_focus(server->seat);
    clear_pointer_constraint(server);
    decoration_pointer_motion(window->decoration, fx, fy, time);
    if (!server->grabbed_window) {
        wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, decoration_cursor(window->decoration));
    }
    return true;
}

// With a server-side decoration the window's box is its outer frame; the client gets what is left inside.
static struct wlr_box xdg_window_geometry(const struct window *window) {
    struct wlr_box box = window->handle->base->geometry;
    const struct decoration_extents extents = frame_extents(window);
    box.width += extents.left + extents.right;
    box.height += extents.top + extents.bottom;
    return box;
}

static struct window_size_limits xdg_window_size_limits(const struct window *window) {
    const struct wlr_xdg_toplevel_state *state = &window->handle->current;
    const struct decoration_extents extents = frame_extents(window);
    const int horizontal = extents.left + extents.right, vertical = extents.top + extents.bottom;
    return (struct window_size_limits){
        .min_width = state->min_width ? state->min_width + horizontal : 0,
        .min_height = state->min_height ? state->min_height + vertical : 0,
        .max_width = state->max_width ? state->max_width + horizontal : 0,
        .max_height = state->max_height ? state->max_height + vertical : 0,
    };
}

static void xdg_window_request_size(struct window *window, int width, int height) {
    window->frame_request_width = width;
    window->frame_request_height = height;
    const struct decoration_extents extents = frame_extents(window);
    if (width > 0) {
        width -= extents.left + extents.right;
        if (width < 1) width = 1;
    }
    if (height > 0) {
        height -= extents.top + extents.bottom;
        if (height < 1) height = 1;
    }
    wlr_xdg_toplevel_set_size(window->handle, width, height);
}

static bool xdg_window_is_activated(const struct window *window) {
    return window->handle->scheduled.activated;
}

static void xdg_window_set_activated(struct window *window, bool activated) {
    wlr_xdg_toplevel_set_activated(window->handle, activated);
    sync_decoration(window);
}

static struct window_identity xdg_window_identity(const struct window *window) {
    return (struct window_identity){
        .title = window->handle->title,
        .app_id = window->handle->app_id,
    };
}

static void xdg_window_request_close(struct window *window) {
    wlr_xdg_toplevel_send_close(window->handle);
}

static void xdg_window_set_suspended(struct window *window, bool suspended) {
    if (window->handle->scheduled.suspended != suspended) {
        wlr_xdg_toplevel_set_suspended(window->handle, suspended);
    }
}

static void xdg_window_set_maximized(struct window *window, bool maximized) {
    wlr_xdg_toplevel_set_maximized(window->handle, maximized);
    sync_decoration(window);
}

static void xdg_window_set_fullscreen(struct window *window, bool fullscreen) {
    wlr_xdg_toplevel_set_fullscreen(window->handle, fullscreen);
    sync_decoration(window);
}

static void xdg_window_schedule_configure(struct window *window) {
    wlr_xdg_surface_schedule_configure(window->handle->base);
}

static struct wlr_output *xdg_window_fullscreen_output(const struct window *window) {
    return window->handle->requested.fullscreen_output;
}

static const struct window_ops xdg_window_ops = {
    .get_geometry = xdg_window_geometry,
    .get_limits = xdg_window_size_limits,
    .request_size = xdg_window_request_size,
    .is_activated = xdg_window_is_activated,
    .set_activated = xdg_window_set_activated,
    .get_identity = xdg_window_identity,
    .request_close = xdg_window_request_close,
    .set_suspended = xdg_window_set_suspended,
    .set_maximized = xdg_window_set_maximized,
    .set_fullscreen = xdg_window_set_fullscreen,
    .schedule_configure = xdg_window_schedule_configure,
    .fullscreen_output = xdg_window_fullscreen_output,
};

static void new_toplevel(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_toplevel);
    struct wlr_xdg_toplevel *handle = data;
    struct compartment_view *view = NULL;
    struct wl_client *client = wl_resource_get_client(handle->resource);
    for (size_t i = 0; i < MAX_COMPARTMENT_VIEWS; i++) {
        if (server->compartment_views[i].client == client) {
            view = &server->compartment_views[i];
            break;
        }
    }
    if (view && view->window) {
        wlr_xdg_toplevel_send_close(handle);
        return;
    }
    struct window *window = calloc(1, sizeof(*window));
    if (!window) {
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    window->server = server;
    window->handle = handle;
    window->ops = &xdg_window_ops;
    window->surface = handle->base->surface;
    struct wlr_scene_tree *container = wlr_scene_tree_create(server->layers[WINDOWS]);
    if (!container) {
        wl_resource_post_no_memory(handle->resource);
        free(window);
        return;
    }
    struct wlr_scene_tree *contents = wlr_scene_xdg_surface_create(container, handle->base);
    if (!contents) {
        wl_resource_post_no_memory(handle->resource);
        wlr_scene_node_destroy(&container->node);
        free(window);
        return;
    }
    if (view) {
        view->window = window;
        window->compartment_view = view;
    }
    window->tree = container;
    window->target.window = window;
    container->node.data = &window->target;
    handle->base->data = contents;
    // Optional: without the helper there is no frame and the client draws its own.
    window->decoration = decoration_create(server->decorations, container, window);
    wl_list_init(&window->mapped_link);
    listen_wayland(&window->surface->events.map, &window->map, xdg_window_map);
    listen_wayland(&window->surface->events.unmap, &window->unmap, xdg_window_unmap);
    listen_wayland(&window->surface->events.commit, &window->commit, window_commit);
    listen_wayland(&handle->events.destroy, &window->destroy, window_destroy);
    listen_wayland(&handle->events.request_maximize, &window->request_maximize, request_maximize);
    listen_wayland(&handle->events.request_fullscreen, &window->request_fullscreen, request_fullscreen);
    listen_wayland(&handle->events.request_move, &window->request_move, request_move);
    listen_wayland(&handle->events.request_resize, &window->request_resize, request_resize);
    listen_wayland(&handle->events.request_minimize, &window->request_minimize, request_minimize);
    listen_wayland(&handle->events.request_show_window_menu, &window->request_show_window_menu,
        request_show_window_menu);
    listen_wayland(&handle->events.set_title, &window->title_changed, window_title_changed);
    listen_wayland(&handle->events.set_app_id, &window->app_id_changed, window_app_id_changed);
}

#if WLR_HAS_XWAYLAND
static void configure_xwayland(struct window *window, int x, int y, int width, int height) {
    wlr_xwayland_surface_configure(window->xsurface,
        x < INT16_MIN ? INT16_MIN : x > INT16_MAX ? INT16_MAX : x,
        y < INT16_MIN ? INT16_MIN : y > INT16_MAX ? INT16_MAX : y,
        width < 1 ? 1 : width > UINT16_MAX ? UINT16_MAX : width,
        height < 1 ? 1 : height > UINT16_MAX ? UINT16_MAX : height);
}

// With a server-side decoration the window's box is its outer frame and the X11 window sits inside it.
static struct wlr_box xwayland_window_geometry(const struct window *window) {
    const struct decoration_extents e = frame_extents(window);
    return (struct wlr_box){.width = window->xsurface->width + e.left + e.right,
        .height = window->xsurface->height + e.top + e.bottom};
}

// Configures the X11 window for an outer frame at x, y of width x height.
static void configure_xwayland_frame(struct window *window, int x, int y, int width, int height) {
    const struct decoration_extents e = frame_extents(window);
    configure_xwayland(window, x + e.left, y + e.top, width - e.left - e.right, height - e.top - e.bottom);
}

static struct window_size_limits xwayland_window_size_limits(const struct window *window) {
    const xcb_size_hints_t *hints = window->xsurface->size_hints;
    struct window_size_limits limits = {.max_width = UINT16_MAX, .max_height = UINT16_MAX};
    if (hints && (hints->flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE)) {
        limits.min_width = hints->min_width <= UINT16_MAX ? hints->min_width : UINT16_MAX;
        limits.min_height = hints->min_height <= UINT16_MAX ? hints->min_height : UINT16_MAX;
    }
    if (hints && (hints->flags & XCB_ICCCM_SIZE_HINT_P_MAX_SIZE)) {
        if (hints->max_width > 0 && hints->max_width < limits.max_width) {
            limits.max_width = hints->max_width;
        }
        if (hints->max_height > 0 && hints->max_height < limits.max_height) {
            limits.max_height = hints->max_height;
        }
    }
    return limits;
}

static void xwayland_window_request_size(struct window *window, int width, int height) {
    configure_xwayland_frame(window, window->tree->node.x, window->tree->node.y, width, height);
}

static void xwayland_window_request_resize_box(struct window *window, const struct wlr_box *box) {
    configure_xwayland_frame(window, box->x, box->y, box->width, box->height);
    const struct decoration_extents e = frame_extents(window);
    wlr_scene_node_set_position(&window->tree->node, window->xsurface->x - e.left, window->xsurface->y - e.top);
    sync_decoration(window);
    sync_taskbar_output(window);
}

static void xwayland_window_set_position(struct window *window, int x, int y) {
    const struct decoration_extents e = frame_extents(window);
    configure_xwayland(window, x + e.left, y + e.top, window->xsurface->width, window->xsurface->height);
}

static bool xwayland_window_is_activated(const struct window *window) {
    return window->xwayland_activated;
}

static void xwayland_window_set_activated(struct window *window, bool activated) {
    window->xwayland_activated = activated && !window->server->locked;
    wlr_xwayland_surface_activate(window->xsurface, window->xwayland_activated);
    sync_decoration(window);
}

static struct window_identity xwayland_window_identity(const struct window *window) {
    return (struct window_identity){.title = window->xsurface->title, .app_id = window->xsurface->class};
}

static void xwayland_window_request_close(struct window *window) {
    wlr_xwayland_surface_close(window->xsurface);
}

static void xwayland_window_set_suspended(struct window *window, bool suspended) {
    if (suspended && window->xwayland_activated) {
        xwayland_window_set_activated(window, false);
    }
}

static void xwayland_window_set_minimized(struct window *window, bool minimized) {
    wlr_xwayland_surface_set_minimized(window->xsurface, minimized);
}

static void xwayland_window_set_maximized(struct window *window, bool maximized) {
    wlr_xwayland_surface_set_maximized(window->xsurface, maximized, maximized);
    sync_decoration(window);
}

static void xwayland_window_set_fullscreen(struct window *window, bool fullscreen) {
    wlr_xwayland_surface_set_fullscreen(window->xsurface, fullscreen);
    sync_decoration(window);
}

static const struct window_ops xwayland_window_ops = {
    .get_geometry = xwayland_window_geometry,
    .get_limits = xwayland_window_size_limits,
    .request_size = xwayland_window_request_size,
    .request_resize_box = xwayland_window_request_resize_box,
    .set_position = xwayland_window_set_position,
    .is_activated = xwayland_window_is_activated,
    .set_activated = xwayland_window_set_activated,
    .get_identity = xwayland_window_identity,
    .request_close = xwayland_window_request_close,
    .set_suspended = xwayland_window_set_suspended,
    .set_minimized = xwayland_window_set_minimized,
    .set_maximized = xwayland_window_set_maximized,
    .set_fullscreen = xwayland_window_set_fullscreen,
};

static void place_xwayland_popup(struct window *window) {
    const struct window *parent = window->xwayland_popup_parent;
    if (parent && window->tree) {
        wlr_scene_node_set_position(&window->tree->node,
            window->xsurface->x - parent->tree->node.x, window->xsurface->y - parent->tree->node.y);
    }
}

static void xwayland_set_geometry(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, set_geometry);
    if (window->xsurface->override_redirect) {
        place_xwayland_popup(window);
    } else if (window->tree) {
        sync_taskbar_output(window);
    }
}

static void xwayland_request_configure(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, request_configure);
    const struct wlr_xwayland_surface_configure_event *event = data;
    struct wlr_xwayland_surface *surface = window->xsurface;
    int x = event->mask & XCB_CONFIG_WINDOW_X ? event->x : surface->x;
    int y = event->mask & XCB_CONFIG_WINDOW_Y ? event->y : surface->y;
    int width = event->mask & XCB_CONFIG_WINDOW_WIDTH ? event->width : surface->width;
    int height = event->mask & XCB_CONFIG_WINDOW_HEIGHT ? event->height : surface->height;
    if (window->tree && window->surface->mapped && !surface->override_redirect) {
        const struct wlr_box box = window_layout_box(window);
        if (window->server->grabbed_window == window) {
            configure_xwayland_frame(window, box.x, box.y, box.width, box.height);
            return;
        }
        if (window->fullscreen || window->maximized) {
            const struct wlr_box area = window->configured_area;
            configure_xwayland_frame(window, box.x, box.y,
                area.width > 0 ? area.width : box.width, area.height > 0 ? area.height : box.height);
            return;
        }
        // X11 may choose its own floating dimensions. The compositor owns placement, inside the frame.
        const struct decoration_extents e = frame_extents(window);
        x = box.x + e.left;
        y = box.y + e.top;
    }
    configure_xwayland(window, x, y, width, height);
}

static void xwayland_tree_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, tree_destroy);
    // The frame lives in this tree (a popup's goes with its parent's): drop it before its nodes go.
    forget_decoration_pointer(window);
    decoration_destroy(window->decoration);
    window->decoration = NULL;
    window->xwayland_contents = NULL;
    window->tree = NULL;
    window->xwayland_popup_parent = NULL;
    wl_list_remove(&window->tree_destroy.link);
}

static void xwayland_window_map(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, map);
    struct wlr_xwayland_surface *surface = window->xsurface;
    if (!window->tree) {
        return;
    }
    struct window *parent = surface->parent ? surface->parent->data : NULL;
    if (parent && (!parent->tree || wl_list_empty(&parent->mapped_link))) {
        parent = NULL;
    }
    if (!surface->override_redirect) {
        update_window_decoration(window);
        map_window(window, parent, surface->maximized_vert && surface->maximized_horz, surface->fullscreen);
        return;
    }
    if (!parent) {
        parent = keyboard_focused_window(window->server);
        if (parent && !parent->xsurface) {
            parent = NULL;
        }
    }
    if (parent) {
        window->xwayland_popup_parent = parent;
        window->tree->node.data = &parent->target;
        wlr_scene_node_reparent(&window->tree->node, parent->tree);
        place_xwayland_popup(window);
        wlr_scene_node_set_enabled(&window->tree->node, true);
    }
}

static void xwayland_window_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, unmap);
    if (window->server->xwayland_press_window == window) {
        window->server->xwayland_press_window = NULL;
    }
    if (!wl_list_empty(&window->mapped_link)) {
        unmap_window(window);
    }
    window->xwayland_activated = false;
    if (window->tree) {
        wlr_scene_node_set_enabled(&window->tree->node, false);
        if (window->xwayland_popup_parent) {
            window->xwayland_popup_parent = NULL;
            window->tree->node.data = &window->target;
            wlr_scene_node_reparent(&window->tree->node, window->server->layers[WINDOWS]);
        }
    }
}

static void xwayland_override_redirect_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, set_override_redirect);
    if (window->surface && window->surface->mapped && window->tree) {
        xwayland_window_unmap(&window->unmap, NULL);
        xwayland_window_map(&window->map, NULL);
    }
}

static void xwayland_associate(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, associate);
    window->surface = window->xsurface->surface;
    listen_wayland(&window->surface->events.map, &window->map, xwayland_window_map);
    listen_wayland(&window->surface->events.unmap, &window->unmap, xwayland_window_unmap);
    window->tree = wlr_scene_tree_create(window->server->layers[WINDOWS]);
    if (!window->tree) {
        wl_resource_post_no_memory(window->surface->resource);
        return;
    }
    window->tree->node.data = &window->target;
    listen_wayland(&window->tree->node.events.destroy, &window->tree_destroy, xwayland_tree_destroyed);
    wlr_scene_node_set_enabled(&window->tree->node, false);
    window->xwayland_contents = wlr_scene_subsurface_tree_create(window->tree, window->surface);
    if (!window->xwayland_contents) {
        wlr_scene_node_destroy(&window->tree->node);
        wl_resource_post_no_memory(window->surface->resource);
        return;
    }
    // Optional: without the helper there is no frame and the X11 window has none, as before.
    window->decoration = decoration_create(window->server->decorations, window->tree, window);
    if (window->surface->mapped) {
        xwayland_window_map(&window->map, NULL);
    }
}

static void xwayland_detach(struct window *window) {
    if (!window->surface) {
        return;
    }
    xwayland_window_unmap(&window->unmap, NULL);
    wl_list_remove(&window->map.link);
    wl_list_remove(&window->unmap.link);
    forget_decoration_pointer(window);
    decoration_destroy(window->decoration);
    window->decoration = NULL;
    window->xwayland_contents = NULL;
    if (window->tree) {
        wlr_scene_node_destroy(&window->tree->node);
    }
    window->surface = NULL;
}

static void xwayland_dissociate(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, dissociate);
    xwayland_detach(window);
}

static void xwayland_destroy_window(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, destroy);
    if (window->server->keyboard_window == window) window->server->keyboard_window = NULL;
    cancel_switcher_for_window(window);
    keyboard_layouts_window_gone(window->server->keyboard_layouts, window);
    overview_forget(window->server->overview, window);
    xwayland_detach(window);
    window->xsurface->data = NULL;
    wl_list_remove(&window->associate.link);
    wl_list_remove(&window->dissociate.link);
    wl_list_remove(&window->destroy.link);
    wl_list_remove(&window->title_changed.link);
    wl_list_remove(&window->app_id_changed.link);
    wl_list_remove(&window->request_configure.link);
    wl_list_remove(&window->request_maximize.link);
    wl_list_remove(&window->request_fullscreen.link);
    wl_list_remove(&window->request_minimize.link);
    wl_list_remove(&window->request_move.link);
    wl_list_remove(&window->request_resize.link);
    wl_list_remove(&window->set_geometry.link);
    wl_list_remove(&window->set_override_redirect.link);
    wl_list_remove(&window->set_decorations.link);
    wl_list_remove(&window->set_window_type.link);
    wl_list_remove(&window->request_skip_taskbar.link);
    free(window);
}

static void xwayland_request_maximize(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, request_maximize);
    if (!wl_list_empty(&window->mapped_link)) {
        maximize_window(window, window->xsurface->maximized_vert && window->xsurface->maximized_horz);
    }
}

static void xwayland_request_fullscreen(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, request_fullscreen);
    if (!wl_list_empty(&window->mapped_link)) {
        fullscreen_window(window, window->xsurface->fullscreen);
    }
}

static void xwayland_request_minimize(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, request_minimize);
    const struct wlr_xwayland_minimize_event *event = data;
    if (wl_list_empty(&window->mapped_link)) {
        return;
    }
    if (event->minimize) {
        minimize_window(window);
    } else if (window->minimized && !window->server->locked && !window->server->focused_layer
            && window_on_current_desktop(window)) {
        activate_task(window);
    }
}

static bool begin_xwayland_grab(struct window *window) {
    struct server *server = window->server;
    const struct wlr_seat_pointer_state *pointer = &server->seat->pointer_state;
    // X11 requests carry no Wayland serial of their own. Match the primary
    // press delivered to this toplevel and require that it still owns focus.
    if (server->xwayland_press_window != window || !window->surface
            || window->xsurface->override_redirect || window->minimized
            || keyboard_focused_window(server) != window || !pointer->focused_client
            || pointer->grab_button != BTN_LEFT || wlr_seat_pointer_has_grab(server->seat)
            || !begin_window_grab(window, pointer->focused_client, server->xwayland_press_serial)) {
        return false;
    }
    server->xwayland_press_window = NULL;
    return true;
}

static void xwayland_request_move(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, request_move);
    begin_xwayland_grab(window);
}

static void xwayland_request_resize(struct wl_listener *listener, void *data) {
    struct window *window = wl_container_of(listener, window, request_resize);
    const struct wlr_xwayland_resize_event *event = data;
    if (valid_resize_edges(event->edges) && begin_xwayland_grab(window)) {
        start_window_resize(window, event->edges);
    }
}

// _MOTIF_WM_HINTS or the window type changed: frame or no frame, as KWin decides for X11 windows.
static void xwayland_decorations_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, set_decorations);
    update_window_decoration(window);
}

static void xwayland_window_type_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, set_window_type);
    update_window_decoration(window);
}

static void xwayland_request_skip_taskbar(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, request_skip_taskbar);
    // wlroots updates the state before emitting the request signal.
    if (!wl_list_empty(&window->mapped_link)) {
        sync_taskbar_window(window);
    }
}

static void new_xwayland_surface(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_xwayland_surface);
    struct wlr_xwayland_surface *surface = data;
    struct window *window = calloc(1, sizeof(*window));
    if (!window) {
        return;
    }
    window->server = server;
    window->xsurface = surface;
    window->ops = &xwayland_window_ops;
    window->target.window = window;
    surface->data = window;
    wl_list_init(&window->mapped_link);
    listen_wayland(&surface->events.associate, &window->associate, xwayland_associate);
    listen_wayland(&surface->events.dissociate, &window->dissociate, xwayland_dissociate);
    listen_wayland(&surface->events.destroy, &window->destroy, xwayland_destroy_window);
    listen_wayland(&surface->events.request_configure, &window->request_configure, xwayland_request_configure);
    listen_wayland(&surface->events.request_maximize, &window->request_maximize, xwayland_request_maximize);
    listen_wayland(&surface->events.request_fullscreen, &window->request_fullscreen, xwayland_request_fullscreen);
    listen_wayland(&surface->events.request_minimize, &window->request_minimize, xwayland_request_minimize);
    listen_wayland(&surface->events.request_move, &window->request_move, xwayland_request_move);
    listen_wayland(&surface->events.request_resize, &window->request_resize, xwayland_request_resize);
    listen_wayland(&surface->events.set_title, &window->title_changed, window_title_changed);
    listen_wayland(&surface->events.set_class, &window->app_id_changed, window_app_id_changed);
    listen_wayland(&surface->events.set_geometry, &window->set_geometry, xwayland_set_geometry);
    listen_wayland(&surface->events.set_override_redirect, &window->set_override_redirect, xwayland_override_redirect_changed);
    listen_wayland(&surface->events.set_decorations, &window->set_decorations, xwayland_decorations_changed);
    listen_wayland(&surface->events.set_window_type, &window->set_window_type, xwayland_window_type_changed);
    listen_wayland(&surface->events.request_skip_taskbar, &window->request_skip_taskbar,
        xwayland_request_skip_taskbar);
}
#endif

static void fit_popup_to_display(struct popup *popup) {
    struct server *server = popup->server;
    struct wlr_surface *root = popup_root_surface(popup->handle->parent);
    if (!root) return;

    struct wlr_xdg_surface *xdg = wlr_xdg_surface_try_from_wlr_surface(root);
    int x, y;
    int geometry_x = 0, geometry_y = 0;
    struct output *output = NULL;
    if (xdg && xdg->role == WLR_XDG_SURFACE_ROLE_TOPLEVEL && xdg->data) {
        struct wlr_scene_tree *tree = xdg->data;
        if (!wlr_scene_node_coords(&tree->node, &x, &y)) return;
        output = window_output(server, x, y);
        geometry_x = xdg->geometry.x;
        geometry_y = xdg->geometry.y;
    } else {
        struct layer *layer;
        wl_list_for_each(layer, &server->layer_surfaces, link) {
            if (layer->handle->surface == root) {
                if (!wlr_scene_node_coords(&layer->scene->tree->node, &x, &y)) return;
                output = layer->output;
                break;
            }
        }
    }
    if (!output || !output->handle->enabled) return;
    struct wlr_box box;
    wlr_output_layout_get_box(server->layout, output->handle, &box);
    if (box.width <= 0 || box.height <= 0) return;
    box.x = layout_coordinate((double)box.x - x + geometry_x);
    box.y = layout_coordinate((double)box.y - y + geometry_y);
    wlr_xdg_popup_unconstrain_from_box(popup->handle, &box);
}

static void popup_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *popup = wl_container_of(listener, popup, commit);
    if (popup->handle->base->initial_commit) {
        fit_popup_to_display(popup);
        wlr_xdg_surface_schedule_configure(popup->handle->base);
    }
}

static void popup_reposition(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *popup = wl_container_of(listener, popup, reposition);
    fit_popup_to_display(popup);
}

static void popup_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *popup = wl_container_of(listener, popup, destroy);
    popup->handle->base->data = NULL;
    wl_list_remove(&popup->commit.link);
    wl_list_remove(&popup->reposition.link);
    wl_list_remove(&popup->destroy.link);
    free(popup);
}

static void attach_popup(struct server *server, struct wlr_xdg_popup *handle, struct wlr_scene_tree *parent) {
    struct popup *popup = calloc(1, sizeof(*popup));
    if (!popup) {
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    handle->base->data = wlr_scene_xdg_surface_create(parent, handle->base);
    if (!handle->base->data) {
        wl_resource_post_no_memory(handle->resource);
        free(popup);
        return;
    }
    popup->server = server;
    popup->handle = handle;
    effects_scene_popup_created(server->effects, handle, handle->base->data);
    listen_wayland(&handle->base->surface->events.commit, &popup->commit, popup_commit);
    listen_wayland(&handle->events.reposition, &popup->reposition, popup_reposition);
    listen_wayland(&handle->events.destroy, &popup->destroy, popup_destroy);
}

static void new_popup(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_popup);
    struct wlr_xdg_popup *handle = data;
    // Layer-shell clients create the popup with no xdg parent and attach it in get_popup.
    if (!handle->parent) {
        return;
    }
    struct wlr_xdg_surface *parent = wlr_xdg_surface_try_from_wlr_surface(handle->parent);
    if (!parent || !parent->data) {
        wl_resource_post_error(handle->base->client->resource,
            XDG_WM_BASE_ERROR_INVALID_POPUP_PARENT, "Popup requires an xdg-shell parent");
        return;
    }
    attach_popup(server, handle, parent->data);
}

static void layer_popup(struct wl_listener *listener, void *data) {
    struct layer *layer = wl_container_of(listener, layer, new_popup);
    attach_popup(layer->server, data, layer->scene->tree);
}

static void layer_map(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer *layer = wl_container_of(listener, layer, map);
    arrange_layers(layer->server);
    if (layer->handle->current.exclusive_zone > 0) {
        recover_floating_windows(layer->server);
    }
    struct layer *exclusive = exclusive_layer(layer->server);
    if (exclusive) {
        focus_layer(layer->server, exclusive);
    } else if (!layer->server->locked && layer->server->private_desktop_session
            && layer_of(layer) == OVERLAY
            && layer->handle->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND
            && wl_resource_get_client(layer->handle->resource) == layer->server->panel_client) {
        // A supervised shell can open a task switcher from its navigation bar.
        // Give the overlay keyboard focus before the first click inside it.
        focus_layer(layer->server, layer);
    }
}

static void release_layer_focus(struct layer *layer) {
    struct server *server = layer->server;
    if (server->focused_layer != layer) return;
    server->focused_layer = NULL;
    if (server->locked) return;
    wlr_seat_keyboard_end_grab(server->seat);
    restore_focus(server);
}

static void layer_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer *layer = wl_container_of(listener, layer, unmap);
    arrange_layers(layer->server);
    release_layer_focus(layer);
}

static void layer_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer *layer = wl_container_of(listener, layer, commit);
    struct wlr_layer_surface_v1 *handle = layer->handle;
    if (!handle->initialized || (!handle->initial_commit && !handle->current.committed)) {
        return;
    }
    struct server *server = layer->server;
    struct wlr_scene_tree *stack = server->layers[layer_of(layer)];
    struct wlr_scene_node *node = &layer->scene->tree->node;
    if (node->parent != stack) {
        wlr_scene_node_reparent(node, stack);
    }
    const struct wlr_box previous = layer->output->usable;
    arrange_layers(server);
    const struct wlr_box usable = layer->output->usable;
    if (handle->surface->mapped && handle->current.exclusive_zone > 0 &&
            (usable.x != previous.x || usable.y != previous.y ||
             usable.width != previous.width || usable.height != previous.height)) {
        recover_floating_windows(server);
    }
    struct layer *exclusive = exclusive_layer(server);
    if (exclusive) {
        focus_layer(server, exclusive);
    } else if (server->focused_layer == layer && handle->current.keyboard_interactive
            != ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND) {
        release_layer_focus(layer);
    }
}

static void layer_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer *layer = wl_container_of(listener, layer, destroy);
    wl_list_remove(&layer->link);
    wl_list_remove(&layer->map.link);
    wl_list_remove(&layer->unmap.link);
    wl_list_remove(&layer->commit.link);
    wl_list_remove(&layer->new_popup.link);
    wl_list_remove(&layer->destroy.link);
    release_layer_focus(layer);
    arrange_layers(layer->server);
    free(layer);
}

static void new_layer(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_layer);
    struct wlr_layer_surface_v1 *handle = data;
    struct output *output = handle->output ? output_for(server, handle->output)
        : window_output(server, server->cursor->x, server->cursor->y);
    if (!output) {
        wlr_layer_surface_v1_destroy(handle);
        return;
    }
    handle->output = output->handle;
    struct layer *layer = calloc(1, sizeof(*layer));
    if (!layer) {
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    layer->server = server;
    layer->output = output;
    layer->handle = handle;
    layer->scene = wlr_scene_layer_surface_v1_create(server->layers[BOTTOM], handle);
    if (!layer->scene) {
        wl_resource_post_no_memory(handle->resource);
        free(layer);
        return;
    }
    layer->target.layer = layer;
    layer->scene->tree->node.data = &layer->target;
    wl_list_insert(&server->layer_surfaces, &layer->link);
    listen_wayland(&handle->surface->events.map, &layer->map, layer_map);
    listen_wayland(&handle->surface->events.unmap, &layer->unmap, layer_unmap);
    listen_wayland(&handle->surface->events.commit, &layer->commit, layer_commit);
    listen_wayland(&handle->events.new_popup, &layer->new_popup, layer_popup);
    listen_wayland(&handle->events.destroy, &layer->destroy, layer_destroy);
}

// Audit item G3: tells the form factor module what input hardware exists.
static void update_form_factor_inputs(struct server *server) {
    if (!server->form_factor) {
        return;
    }
    struct form_factor_inputs inputs = {0};
    const struct device *device;
    wl_list_for_each(device, &server->devices, link) {
        if (device->handle->type == WLR_INPUT_DEVICE_POINTER) {
            inputs.pointer_devices++;
        } else if (device->handle->type == WLR_INPUT_DEVICE_TOUCH) {
            inputs.touch_devices++;
        }
    }
    const struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output->handle->enabled && !output_is_internal_panel(output->handle)) {
            inputs.external_display = true;
        }
    }
    const struct tablet_switch *tablet_switch;
    wl_list_for_each(tablet_switch, &server->tablet_switches, link) {
        if (tablet_switch->reported) {
            inputs.has_tablet_switch = true;
            inputs.tablet_switch_on |= tablet_switch->on;
        }
    }
    form_factor_set_inputs(server->form_factor, &inputs);
}

static struct text_input *focused_text_input(struct server *server) {
    struct text_input *entry;
    wl_list_for_each(entry, &server->text_inputs, link) {
        if (entry->input->focused_surface && entry->input->current_enabled) {
            return entry;
        }
    }
    return NULL;
}

// Keeps the on-screen keyboard's context on the focused, enabled text field
// (docs/input-method-v1-design.md steps 1, 2 and 4). Never while locked: lock
// surfaces get no text input. For a password, PIN, hidden or sensitive field
// the keyboard gets the content type but not the text already there.
static void sync_input_method(struct server *server) {
    if (!server->input_method) {
        return;
    }
    struct text_input *target = server->locked ? NULL : focused_text_input(server);
    if (target != server->input_method_target) {
        if (server->input_method_target) {
            input_method_v1_deactivate(server->input_method);
            server->input_method_target = NULL;
        }
        // KWin's textInputV3EnabledChanged: a kept preedit is dropped when the field goes.
        input_method_forget_pending(server);
        if (target) {
            const struct wlr_text_input_v3 *input = target->input;
            if (input_method_v1_activate(server->input_method, input->current.content_type.hint,
                    input_method_v1_purpose(input->current.content_type.purpose), ++server->input_method_serial)) {
                server->input_method_target = target;
                server->input_panel_wanted = input_panel_should_show(server) || server->input_panel_forced;
            }
        }
        if (!server->input_method_target) {
            server->input_panel_wanted = false;
            server->input_panel_forced = false;
        }
        update_input_panel(server);
    }
    if (server->input_method_target) {
        const struct wlr_text_input_v3 *input = server->input_method_target->input;
        const bool share = !input_method_sensitive_field(input->current.content_type.hint,
                input->current.content_type.purpose)
            && (input->current.features & WLR_TEXT_INPUT_V3_FEATURE_SURROUNDING_TEXT)
            && input->current.surrounding.text;
        input_method_v1_update(server->input_method, share ? input->current.surrounding.text : "",
            share ? input->current.surrounding.cursor : 0, share ? input->current.surrounding.anchor : 0,
            ++server->input_method_serial);
    }
}

static void update_text_input_support(struct server *server) {
    bool supported = false;
    const struct text_input *entry;
    wl_list_for_each(entry, &server->text_inputs, link) {
        supported |= entry->input->focused_surface && entry->input->current_enabled;
    }
    virtual_keyboard_set_client_supports_text_input(server->virtual_keyboard, supported);
    sync_input_method(server);
    kwin_virtual_keyboard_dbus_changed(server->kwin_virtual_keyboard);
}

static void text_input_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct text_input *entry = wl_container_of(listener, entry, commit);
    update_text_input_support(entry->server);
}

static void text_input_disabled(struct wl_listener *listener, void *data) {
    (void)data;
    struct text_input *entry = wl_container_of(listener, entry, disable);
    update_text_input_support(entry->server);
}

static void text_input_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct text_input *entry = wl_container_of(listener, entry, destroy);
    struct server *server = entry->server;
    if (server->input_method_target == entry) {
        input_method_v1_deactivate(server->input_method);
        server->input_method_target = NULL;
    }
    wl_list_remove(&entry->commit.link);
    wl_list_remove(&entry->disable.link);
    wl_list_remove(&entry->destroy.link);
    wl_list_remove(&entry->link);
    free(entry);
    update_text_input_support(server);
}

static void text_input_focus(struct server *server, struct text_input *entry, struct wlr_surface *surface) {
    struct wlr_text_input_v3 *input = entry->input;
    const bool same_client = surface && !server->locked
        && wl_resource_get_client(surface->resource) == wl_resource_get_client(input->resource);
    if (input->focused_surface && (!same_client || input->focused_surface != surface)) {
        wlr_text_input_v3_send_leave(input);
    }
    if (same_client && input->focused_surface != surface) {
        wlr_text_input_v3_send_enter(input, surface);
    }
}

static void keyboard_focus_changed(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, keyboard_focus_change);
    const struct wlr_seat_keyboard_focus_change_event *event = data;
    struct text_input *entry;
    wl_list_for_each(entry, &server->text_inputs, link) {
        text_input_focus(server, entry, event->new_surface);
    }
    update_text_input_support(server);
    // SwitchMode Window, WinClass and Desktop follow the active window (KWin's windowActivated).
    struct window *focused = keyboard_focused_window(server);
    keyboard_layouts_focus(server->keyboard_layouts, focused,
        focused ? focused->ops->get_identity(focused).app_id : NULL, (int)server->workspace);
}

static void new_text_input(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_text_input);
    struct text_input *entry = calloc(1, sizeof(*entry));
    if (!entry) {
        return;
    }
    entry->server = server;
    entry->input = data;
    wl_list_insert(&server->text_inputs, &entry->link);
    listen_wayland(&entry->input->events.commit, &entry->commit, text_input_changed);
    listen_wayland(&entry->input->events.disable, &entry->disable, text_input_disabled);
    listen_wayland(&entry->input->events.destroy, &entry->destroy, text_input_destroyed);
    text_input_focus(server, entry, server->seat->keyboard_state.focused_surface);
}

static void update_seat_devices(struct server *server) {
    uint32_t capabilities = 0;
    struct wlr_keyboard *keyboard = NULL;
    struct wlr_keyboard *old_keyboard = wlr_seat_get_keyboard(server->seat);
    struct device *device;
    wl_list_for_each(device, &server->devices, link) {
        if (device->handle->type == WLR_INPUT_DEVICE_POINTER) {
            capabilities |= WL_SEAT_CAPABILITY_POINTER;
        } else if (device->handle->type == WLR_INPUT_DEVICE_TOUCH) {
            capabilities |= WL_SEAT_CAPABILITY_TOUCH;
        } else {
            capabilities |= WL_SEAT_CAPABILITY_KEYBOARD;
            struct wlr_keyboard *candidate = wlr_keyboard_from_input_device(device->handle);
            if (!keyboard || candidate == old_keyboard) {
                keyboard = candidate;
            }
        }
    }
    update_form_factor_inputs(server);
    if (keyboard != old_keyboard) {
        wlr_seat_set_keyboard(server->seat, keyboard);
    }
    // A later keyboard must send enter again, even if the same window is active.
    if (!keyboard) {
        wlr_seat_keyboard_clear_focus(server->seat);
    }
    wlr_seat_set_capabilities(server->seat, capabilities);
    if (keyboard && !old_keyboard) {
        if (server->locked) {
            focus_lock_surface(server, NULL);
        } else if (server->focused_layer) {
            focus_layer(server, server->focused_layer);
        } else {
            restore_focus(server);
        }
    }
}

/* The overlay has no client surface, never takes the seat, and cannot receive pointer input. */
static bool switcher_pass_pointer(struct wlr_scene_buffer *buffer, double *x, double *y) {
    (void)buffer;
    (void)x;
    (void)y;
    return false;
}

static struct wlr_box switcher_window_geometry(void *data) {
    struct window *window = data;
    return window->ops->get_geometry(window);
}

// The Thumbnail Grid (KDE's default switcher). False when it can't be drawn here; the list is the fallback.
static bool show_switcher_grid(struct server *server, struct wlr_output *output, struct wlr_box box) {
    if (server->switcher_touch_output || server->switcher_config.layout != SWITCHER_LAYOUT_GRID) return false;
    struct switcher_view_window windows[SWITCHER_MAX_WINDOWS];
    for (size_t i = 0; i < server->switcher_count; i++) {
        struct window *w = server->switcher_windows[i];
        struct window_identity identity = w->ops->get_identity(w);
        windows[i] = (struct switcher_view_window){.surface = w->surface, .geometry = switcher_window_geometry,
            .data = w, .title = identity.title, .app_id = identity.app_id, .minimized = w->minimized};
    }
    if (!server->switcher_view) server->switcher_view = switcher_view_create(server->layers[WINDOW_SWITCHER]);
    const double scale = output->scale > 3 ? 3 : output->scale < 1 ? 1 : output->scale;
    if (server->switcher_view && switcher_view_show(server->switcher_view, windows, server->switcher_count,
            server->switcher_selected, box.x, box.y, box.width, box.height, scale)) {
        return true;
    }
    switcher_view_destroy(server->switcher_view);
    server->switcher_view = NULL;
    return false;
}

static bool show_switcher(struct server *server) {
    struct wlr_output *output = server->switcher_touch_output;
    if (!output) output = launcher_output(server);
    if (!output || !output->enabled) return false;
    struct wlr_box box;
    wlr_output_layout_get_box(server->layout, output, &box);
    server->switcher_shown = true;
    if (server->switcher_config.highlight && !server->switcher_touch_output
            && server->switcher_selected < server->switcher_count) {
        highlight_switcher_window(server, server->switcher_windows[server->switcher_selected]);
    }
    if (show_switcher_grid(server, output, box)) return true;
    if (box.width < 212 || box.height < 133) return false;
    const int width = box.width > 592 ? 560 : box.width - 32;
    size_t rows = (box.height - 97) / 36;
    if (rows > SWITCHER_MAX_ROWS) rows = SWITCHER_MAX_ROWS;
    if (rows > server->switcher_count) rows = server->switcher_count;
    const size_t first = switcher_first_row(server->switcher_count, server->switcher_selected, rows);
    const int height = 61 + 36 * (int)rows;
    struct switcher_entry entries[SWITCHER_MAX_WINDOWS];
    for (size_t i = first; i < first + rows; i++) {
        struct window *w = server->switcher_windows[i];
        struct window_identity identity = w->ops->get_identity(w);
        entries[i] = (struct switcher_entry){
            .title = identity.title, .app_id = identity.app_id, .minimized = w->minimized};
    }
    double scale = output->scale > 3 ? 3 : output->scale < 1 ? 1 : output->scale;
    struct wlr_buffer *pixels = switcher_render(entries, server->switcher_count,
        server->switcher_selected, first, rows, width, height, scale, server->switcher_touch_output != NULL);
    if (!pixels) return false;
    if (!server->switcher_surface) {
        server->switcher_surface = wlr_scene_buffer_create(server->layers[WINDOW_SWITCHER], pixels);
        if (server->switcher_surface) server->switcher_surface->point_accepts_input = switcher_pass_pointer;
    } else {
        wlr_scene_buffer_set_buffer(server->switcher_surface, pixels);
    }
    wlr_buffer_drop(pixels);
    if (!server->switcher_surface) return false;
    wlr_scene_buffer_set_dest_size(server->switcher_surface, width, height);
    server->switcher_touch_box = (struct wlr_box){
        box.x + (box.width - width) / 2, box.y + (box.height - height) / 2, width, height};
    server->switcher_touch_first = first;
    server->switcher_touch_rows = rows;
    wlr_scene_node_set_position(&server->switcher_surface->node,
        server->switcher_touch_box.x, server->switcher_touch_box.y);
    return true;
}

static int switcher_delay_done(void *data) {
    struct server *server = data;
    if (server->switcher_device && !server->switcher_shown && !show_switcher(server)) cancel_switcher(server);
    return 0;
}

// Opens or steps the switcher. `modifier` is the held key whose release picks the window (0 for touch);
// `current_app` lists only the focused application's windows (Walk Through Windows of Current Application).
static bool step_switcher_on_output_for(struct device *device, bool backward, struct wlr_output *touch_output,
        uint32_t modifier, bool current_app) {
    struct server *server = device->server;
    if (server->switcher_device != device) {
        cancel_switcher(server);
        switcher_config_defaults(&server->switcher_config);
        switcher_config_load(&server->switcher_config, "TabBox");
        struct window *focused = keyboard_focused_window(server);
        const char *focused_app = focused ? focused->ops->get_identity(focused).app_id : NULL;
        struct window *candidates_windows[SWITCHER_MAX_WINDOWS];
        struct switcher_candidate candidates[SWITCHER_MAX_WINDOWS];
        size_t count = 0;
        unsigned stacking = 0;
        struct window *window;
        wl_list_for_each(window, &server->mapped_windows, mapped_link) {
            if (!window->surface || !window->surface->mapped
                    || plasma_shell_is_applet_popup(server->plasma_shell, window->surface)) continue;
            candidates_windows[count] = window;
            candidates[count] = (struct switcher_candidate){.app_id = window->ops->get_identity(window).app_id,
                .minimized = window->minimized, .current_desktop = window_on_current_desktop(window),
                .stacking = stacking++};
            if (++count == SWITCHER_MAX_WINDOWS) break;
        }
        size_t chosen[SWITCHER_MAX_WINDOWS];
        // Touch keeps the plain list of this desktop's windows.
        struct switcher_config touch_config;
        switcher_config_defaults(&touch_config);
        const size_t picked = switcher_choose(candidates, count,
            touch_output ? &touch_config : &server->switcher_config, current_app, focused_app, chosen);
        size_t anchor = SWITCHER_MAX_WINDOWS;
        for (size_t i = 0; i < picked; i++) {
            if (candidates_windows[chosen[i]] == focused) anchor = server->switcher_count;
            server->switcher_windows[server->switcher_count++] = candidates_windows[chosen[i]];
        }
        if (server->switcher_count < 2) {
            cancel_switcher(server);
            return false; /* Preserve the single-window/panel fallback. */
        }
        server->switcher_device = device;
        server->switcher_touch_output = touch_output;
        server->switcher_selected = anchor;
        server->switcher_modifier = touch_output ? 0 : modifier;
        server->switcher_selected = switcher_step(server->switcher_count, server->switcher_selected, backward);
        if (touch_output) {
            if (!show_switcher(server)) {
                cancel_switcher(server);
                return false;
            }
            return true;
        }
        // KDE shows the popup after [TabBox] DelayTime, so a quick Alt+Tab only switches.
        if (!server->switcher_config.show_popup) return true;
        if (server->switcher_config.delay_ms > 0) {
            if (!server->switcher_delay) {
                server->switcher_delay = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
                    switcher_delay_done, server);
            }
            if (server->switcher_delay) {
                wl_event_source_timer_update(server->switcher_delay, server->switcher_config.delay_ms);
                return true;
            }
        }
        if (!show_switcher(server)) {
            cancel_switcher(server);
            return false;
        }
        return true;
    }
    server->switcher_selected = switcher_step(server->switcher_count, server->switcher_selected, backward);
    if (server->switcher_shown && !show_switcher(server)) {
        cancel_switcher(server);
        return false;
    }
    return true;
}

static bool step_switcher_on_output(struct device *device, bool backward, struct wlr_output *touch_output) {
    return step_switcher_on_output_for(device, backward, touch_output, WLR_MODIFIER_ALT, false);
}

static void commit_switcher(struct server *server) {
    if (server->switcher_selected >= server->switcher_count) {
        cancel_switcher(server);
        return;
    }
    struct window *window = server->switcher_windows[server->switcher_selected];
    cancel_switcher(server);
    if (server->locked || server->sleep_veil || exclusive_layer(server)
            || !window->surface || !window->surface->mapped) return;
    // [TabBox] DesktopMode=0 lists other desktops' windows; picking one goes to its desktop, as KWin does.
    if (!window_on_current_desktop(window)) select_workspace(server, window_desktop(window), false);
    if (!window_on_current_desktop(window)) return;
    restore_window(window);
    focus_window(server, window);
}

// Overview, Present Windows and Grid View (tracker #1017 piece C). The compositor hands the overview plain
// data about windows, displays and desktops; it calls back to activate, close or switch.
static void pointer_motion(struct server *server, uint32_t time);

static bool open_overview(struct server *server, enum overview_mode mode) {
    if (!server->overview || server->locked || server->sleep_veil) return false;
    cancel_switcher(server);
    struct overview_window windows[OVERVIEW_MAX_WINDOWS];
    size_t count = 0;
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (count == OVERVIEW_MAX_WINDOWS) break;
        if (!window->surface || !window->surface->mapped
                || plasma_shell_is_applet_popup(server->plasma_shell, window->surface)) continue;
        const struct window_identity identity = window->ops->get_identity(window);
        windows[count++] = (struct overview_window){.handle = window, .surface = window->surface,
            .geometry = switcher_window_geometry, .box = window_layout_box(window), .desktop = window_desktop(window),
            .desktops = window->desktops, .minimized = window->minimized, .title = identity.title,
            .app_id = identity.app_id};
    }
    struct overview_output outputs[OVERVIEW_MAX_OUTPUTS];
    size_t output_count = 0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output_count == OVERVIEW_MAX_OUTPUTS) break;
        if (!output->handle->enabled || !wlr_output_layout_get(server->layout, output->handle)) continue;
        struct wlr_box box;
        wlr_output_layout_get_box(server->layout, output->handle, &box);
        struct overview_output *entry = &outputs[output_count++];
        *entry = (struct overview_output){.box = box, .scale = output->handle->scale};
        // The shell's wallpaper on this output, shown dimmed behind the overview.
        struct layer *layer;
        wl_list_for_each(layer, &server->layer_surfaces, link) {
            struct wlr_surface *surface = layer->handle->surface;
            if (layer->output != output || layer_of(layer) != BACKGROUND || !surface->mapped) continue;
            entry->background = surface;
            entry->background_box = (struct wlr_box){layer->scene->tree->node.x, layer->scene->tree->node.y,
                surface->current.width, surface->current.height};
            break;
        }
    }
    struct window *focused = keyboard_focused_window(server);
    const char *app = focused ? focused->ops->get_identity(focused).app_id : NULL;
    // Desktops and their rows come from piece D's virtual desktop manager.
    const struct overview_desktops desktops = {.count = virtual_desktops_count(server->desktops),
        .current = server->workspace, .rows = virtual_desktops_rows(server->desktops)};
    if (!overview_open(server->overview, mode, windows, count, outputs, output_count, desktops, app)) return false;
    // Nothing reaches a client while it is open: grabs end, the pointer leaves every surface.
    finish_window_grab(server);
    wlr_seat_pointer_end_grab(server->seat);
    wlr_seat_keyboard_end_grab(server->seat);
    wlr_seat_pointer_notify_clear_focus(server->seat);
    wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
    return true;
}

static void toggle_overview(struct server *server, enum overview_mode mode) {
    if (overview_current_mode(server->overview) == mode) overview_close(server->overview);
    else open_overview(server, mode);
}

static void overview_activate(void *data, void *handle) {
    struct server *server = data;
    struct window *window = handle;
    if (server->locked || !window->surface || !window->surface->mapped) return;
    if (!window_on_current_desktop(window)) select_workspace(server, window_desktop(window), false);
    if (!window_on_current_desktop(window)) return;
    restore_window(window);
    focus_window(server, window);
}

static void overview_close_window(void *data, void *handle) {
    (void)data;
    struct window *window = handle;
    window->ops->request_close(window);
}

// A window dropped on a desktop goes to that desktop only (KWin's Workspace.sendClientToDesktop).
static void overview_move_to_desktop(void *data, void *handle, unsigned desktop) {
    struct server *server = data;
    if (desktop >= virtual_desktops_count(server->desktops)) return;
    set_window_desktops(handle, window_desktops_only(desktop), false);
}

static void overview_select_desktop(void *data, unsigned desktop, bool stay_open) {
    struct server *server = data;
    const enum overview_mode mode = overview_current_mode(server->overview);
    select_workspace(server, desktop, false);
    if (stay_open && mode != OVERVIEW_CLOSED) open_overview(server, mode);
}

// Keys while the overview is open go to it, and so do the releases of keys it saw pressed.
static bool overview_key_event(struct device *device, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    struct server *server = device->server;
    const uint32_t code = event->keycode;
    const bool tracked = code < 256 && (device->overview_keys[code / 8] & (1u << (code % 8)));
    if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        if (!tracked) return false;
        device->overview_keys[code / 8] &= (uint8_t)~(1u << (code % 8));
        return true;
    }
    if (overview_current_mode(server->overview) == OVERVIEW_CLOSED) return false;
    // The shortcuts that open, switch or close a mode keep working (switching_shortcut).
    const uint32_t modifiers = wlr_keyboard_get_modifiers(keyboard)
        & (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT | WLR_MODIFIER_ALT | WLR_MODIFIER_CTRL);
    if ((modifiers == WLR_MODIFIER_LOGO && (code == KEY_W || code == KEY_G))
            || ((modifiers == WLR_MODIFIER_LOGO || modifiers == WLR_MODIFIER_CTRL)
                && (code == KEY_F7 || code == KEY_F9 || code == KEY_F10))) {
        return false;
    }
    if (code < 256) device->overview_keys[code / 8] |= (uint8_t)(1u << (code % 8));
    const xkb_keysym_t keysym = xkb_state_key_get_one_sym(keyboard->xkb_state, code + 8);
    const uint32_t codepoint = (modifiers & (WLR_MODIFIER_CTRL | WLR_MODIFIER_LOGO | WLR_MODIFIER_ALT))
        ? 0 : xkb_state_key_get_utf32(keyboard->xkb_state, code + 8);
    overview_key(server->overview, keysym, codepoint);
    if (overview_current_mode(server->overview) == OVERVIEW_CLOSED) pointer_motion(server, event->time_msec);
    return true;
}

// KWin's switching shortcuts that the shortcut table above doesn't hold (tracker #1017 piece C).
enum {
    SWITCHING_KEY_GRAVE = 1u << 0,
    SWITCHING_KEY_W = 1u << 1,
    SWITCHING_KEY_G = 1u << 2,
    SWITCHING_KEY_F7 = 1u << 3,
    SWITCHING_KEY_F9 = 1u << 4,
    SWITCHING_KEY_F10 = 1u << 5,
};

static uint32_t switching_key_bit(uint32_t keycode) {
    switch (keycode) {
    case KEY_GRAVE: return SWITCHING_KEY_GRAVE;
    case KEY_W: return SWITCHING_KEY_W;
    case KEY_G: return SWITCHING_KEY_G;
    case KEY_F7: return SWITCHING_KEY_F7;
    case KEY_F9: return SWITCHING_KEY_F9;
    case KEY_F10: return SWITCHING_KEY_F10;
    default: return 0;
    }
}

// Walk Through Windows of Current Application: Alt+` and Meta+`, with Shift (Alt+~) in reverse.
static bool switching_shortcut(struct device *device, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    const uint32_t bit = switching_key_bit(event->keycode);
    if (!bit) return false;
    if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        if (!(device->switching_swallowed & bit)) return false;
        device->switching_swallowed &= ~bit;
        return true;
    }
    struct server *server = device->server;
    const uint32_t modifiers = wlr_keyboard_get_modifiers(keyboard)
        & (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT | WLR_MODIFIER_ALT | WLR_MODIFIER_CTRL);
    const uint32_t base = modifiers & ~WLR_MODIFIER_SHIFT;
    const bool can_navigate = !server->focused_layer || panel_owns_on_demand_focus(server);
    if (server->locked || server->sleep_veil || server->grabbed_window || !can_navigate) return false;
    if (bit == SWITCHING_KEY_GRAVE && (base == WLR_MODIFIER_ALT || base == WLR_MODIFIER_LOGO)) {
        step_switcher_on_output_for(device, modifiers & WLR_MODIFIER_SHIFT, NULL, base, true);
        device->switching_swallowed |= bit;
        return true;
    }
    // Overview Meta+W, Grid View Meta+G; Present Windows Ctrl/Meta+F9 (this desktop), F10 (all), F7 (this app).
    enum overview_mode mode = OVERVIEW_CLOSED;
    if (modifiers == WLR_MODIFIER_LOGO && bit == SWITCHING_KEY_W) mode = OVERVIEW_OVERVIEW;
    else if (modifiers == WLR_MODIFIER_LOGO && bit == SWITCHING_KEY_G) mode = OVERVIEW_GRID;
    else if (modifiers == WLR_MODIFIER_LOGO || modifiers == WLR_MODIFIER_CTRL) {
        mode = bit == SWITCHING_KEY_F9 ? OVERVIEW_PRESENT : bit == SWITCHING_KEY_F10 ? OVERVIEW_PRESENT_ALL
            : bit == SWITCHING_KEY_F7 ? OVERVIEW_PRESENT_CLASS : OVERVIEW_CLOSED;
    }
    if (mode == OVERVIEW_CLOSED || !server->overview) return false;
    device->switching_swallowed |= bit;
    wlr_seat_set_keyboard(server->seat, keyboard);
    toggle_overview(server, mode);
    if (overview_current_mode(server->overview) == OVERVIEW_CLOSED) pointer_motion(server, event->time_msec);
    return true;
}

static bool keyboard_shortcut(struct device *device, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    const uint32_t shortcut = shortcut_for_key(event->keycode);
    if (!shortcut) {
        return false;
    }
    if (device->swallowed_shortcuts & shortcut) {
        if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
            device->swallowed_shortcuts &= ~shortcut;
            if (device->server->volume_repeat_device == device && device->server->volume_repeat_key == shortcut) {
                stop_volume_repeat(device->server);
            }
        }
        return true;
    }
    if (event->state != WL_KEYBOARD_KEY_STATE_PRESSED) {
        return false;
    }

    struct server *server = device->server;
    uint32_t modifiers = wlr_keyboard_get_modifiers(keyboard);
    const uint32_t shortcut_modifiers =
        WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT | WLR_MODIFIER_ALT | WLR_MODIFIER_CTRL;
    modifiers &= shortcut_modifiers;
    const bool can_navigate = !server->focused_layer || panel_owns_on_demand_focus(server);
    if (shortcut == CAPTURE_KEY && modifiers == (WLR_MODIFIER_CTRL | WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT)
            && server->share_count > 0 && !server->locked) {
        device->swallowed_shortcuts |= shortcut;
        stop_all_shares(server);
        return true;
    }
    if (shortcut == CAPTURE_KEY && modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT)
            && server->share_count > 0 && !server->locked
            && (!server->focused_layer || any_active_share(server))) {
        device->swallowed_shortcuts |= shortcut;
        toggle_capture(server);
        return true;
    }
    if (shortcut == CONTROL_KEY && modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT)
            && server->share_count > 0 && !server->locked && any_active_share(server)) {
        device->swallowed_shortcuts |= shortcut;
        toggle_control(server);
        return true;
    }
    if (shortcut == EXIT_KEY && modifiers == WLR_MODIFIER_LOGO
            && server->open_home && !server->locked && can_navigate) {
        device->swallowed_shortcuts |= shortcut;
        start_child(server, server->open_home, OPEN_HOME_CHILD);
        return true;
    }
    if (shortcut == PANEL_KEY && modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT)
            && server->panel && !server->locked && !server->focused_layer) {
        device->swallowed_shortcuts |= shortcut;
        if (!server->panel_pid && !server->panel_client) {
            server->panel_recovery_attempted = false;
        }
        start_child(server, server->panel, PANEL_CHILD);
        return true;
    }
    if (shortcut == MINIMIZE_KEY && !server->locked && !server->focused_layer
            && (modifiers == WLR_MODIFIER_LOGO || modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT))) {
        device->swallowed_shortcuts |= shortcut;
        wlr_seat_set_keyboard(server->seat, keyboard);
        if (modifiers & WLR_MODIFIER_SHIFT) {
            restore_minimized_window(server);
        } else {
            struct window *window = keyboard_focused_window(server);
            if (window) {
                minimize_window(window);
            }
        }
        return true;
    }
    const bool move_to_workspace = modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT);
    if (shortcut >= WORKSPACE_KEY && shortcut < CAPTURE_KEY && !server->locked && can_navigate
            && (modifiers == WLR_MODIFIER_LOGO || (move_to_workspace && !server->focused_layer))) {
        device->swallowed_shortcuts |= shortcut;
        wlr_seat_set_keyboard(server->seat, keyboard);
        select_workspace(server, event->keycode - KEY_1, move_to_workspace);
        return true;
    }
    const uint32_t switch_modifier = modifiers & ~WLR_MODIFIER_SHIFT;
    const bool switch_key = shortcut == SWITCH_KEY
        && (switch_modifier == WLR_MODIFIER_LOGO || switch_modifier == WLR_MODIFIER_ALT);
    const bool switch_backward = switch_key && (modifiers & WLR_MODIFIER_SHIFT);
    // Walk Through Windows: Alt+Tab and Meta+Tab, Shift for reverse (KWin's TabBox::initShortcuts).
    if (switch_key && !server->locked && !server->sleep_veil && !server->grabbed_window && can_navigate
            && step_switcher_on_output_for(device, switch_backward, NULL, switch_modifier, false)) {
        device->swallowed_shortcuts |= shortcut;
        return true;
    }
    const bool switch_window = switch_key && !switch_backward;
    if (switch_backward && !server->locked && can_navigate) {
        device->swallowed_shortcuts |= shortcut;
        struct window *current = next_workspace_window(server, &server->mapped_windows);
        struct window *window;
        wl_list_for_each_reverse(window, &server->mapped_windows, mapped_link) {
            if (!window_visible(window)) continue;
            if (window != current || server->focused_layer) {
                wlr_seat_set_keyboard(server->seat, keyboard);
                focus_window(server, window);
            }
            break;
        }
        return true;
    }
    const bool close_window = (shortcut == CLOSE_KEY && modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT))
        || (shortcut == ALT_CLOSE_KEY && modifiers == WLR_MODIFIER_ALT);
    // Window keys as KWin binds them (useractions.cpp): Meta+arrows quick tile, Meta+PgUp maximize, Meta+PgDown
    // minimize, Meta+Backspace untile or restore. MAXIMIZE_KEY is the Up arrow.
    const bool maximize = shortcut == WINDOW_PAGE_KEY && event->keycode == KEY_PAGEUP && modifiers == WLR_MODIFIER_LOGO;
    const bool minimize_window_key = shortcut == WINDOW_PAGE_KEY && event->keycode == KEY_PAGEDOWN
        && modifiers == WLR_MODIFIER_LOGO;
    const bool restore_window_key = shortcut == RESTORE_KEY && modifiers == WLR_MODIFIER_LOGO;
    const bool fullscreen = shortcut == FULLSCREEN_KEY && modifiers == WLR_MODIFIER_LOGO;
    const bool tile = (shortcut == PREVIOUS_DISPLAY_KEY || shortcut == NEXT_DISPLAY_KEY || shortcut == DOWN_KEY
            || shortcut == MAXIMIZE_KEY) && modifiers == WLR_MODIFIER_LOGO;
    const bool move_display = (shortcut == NEXT_DISPLAY_KEY || shortcut == PREVIOUS_DISPLAY_KEY) && modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT);
    if (!server->locked && ((switch_window && can_navigate) ||
            (!server->focused_layer && (close_window || maximize || fullscreen || move_display || tile
                || minimize_window_key || restore_window_key)))) {
        device->swallowed_shortcuts |= shortcut;
        struct window *current = switch_window ? next_workspace_window(server, &server->mapped_windows)
            : keyboard_focused_window(server);
        if (!current) {
            return true;
        }
        if (close_window) {
            if (!current->not_closeable) current->ops->request_close(current);
        } else if (tile) {
            quick_tile_shortcut(current, shortcut == PREVIOUS_DISPLAY_KEY ? TILE_LEFT
                : shortcut == NEXT_DISPLAY_KEY ? TILE_RIGHT : shortcut == MAXIMIZE_KEY ? TILE_TOP : TILE_BOTTOM);
        } else if (minimize_window_key) {
            minimize_window(current);
        } else if (restore_window_key) {
            untile_or_restore_window(current);
        } else if (maximize) {
            maximize_window(current, !current->maximized);
        } else if (move_display) {
            move_window_to_display(current, shortcut == PREVIOUS_DISPLAY_KEY);
        } else if (fullscreen) {
            fullscreen_window(current, !current->fullscreen);
        } else {
            struct window *next = next_workspace_window(server, &current->mapped_link);
            if (!next) {
                if (server->focused_layer) {
                    wlr_seat_set_keyboard(server->seat, keyboard);
                    focus_window(server, current);
                }
                return true;
            }
            set_window_activated(current, false);
            wl_list_remove(&current->mapped_link);
            wl_list_insert(server->mapped_windows.prev, &current->mapped_link);
            wlr_seat_set_keyboard(server->seat, keyboard);
            focus_window(server, next);
        }
        return true;
    }
    if (!server->locked && server->screenshot_copy && modifiers == 0 && shortcut == SCREENSHOT_KEY) {
        device->swallowed_shortcuts |= shortcut;
        start_screenshot(server);
        return true;
    }
    if (!server->locked && server->wpctl && modifiers == 0 &&
            (shortcut & (VOLUME_UP_KEY | VOLUME_DOWN_KEY | MUTE_KEY | MIC_MUTE_KEY))) {
        enum child_kind kind;
        switch (shortcut) {
        case VOLUME_UP_KEY: kind = VOLUME_UP_CHILD; break;
        case VOLUME_DOWN_KEY: kind = VOLUME_DOWN_CHILD; break;
        case MUTE_KEY: kind = MUTE_CHILD; break;
        default: kind = MIC_MUTE_CHILD; break;
        }
        device->swallowed_shortcuts |= shortcut;
        if (shortcut == VOLUME_UP_KEY || shortcut == VOLUME_DOWN_KEY) {
            start_volume_repeat(device, shortcut);
        }
        if (server->audio_pending < sizeof(server->audio_queue) / sizeof(server->audio_queue[0])) {
            server->audio_queue[server->audio_pending++] = kind;
            run_pending_audio(server);
        }
        return true;
    }
    const char *program = NULL;
    const bool lock_shortcut = shortcut == LOCK_KEY
        || (shortcut == LAVENDER_LOCK_KEY && server->lavender_lock_shortcut);
    if (lock_shortcut && modifiers == WLR_MODIFIER_LOGO && server->locker) {
        program = server->locker;
    } else if (server->locked) {
        return false;
    } else if (shortcut == TERMINAL_KEY && modifiers == WLR_MODIFIER_LOGO && server->terminal) {
        program = server->terminal;
    } else if (shortcut == LAUNCHER_KEY && modifiers == WLR_MODIFIER_LOGO && server->launcher) {
        program = server->launcher;
    } else if ((shortcut == RUNNER_KEY || shortcut == RUNNER_F2_KEY) &&
            modifiers == WLR_MODIFIER_ALT && server->runner) {
        program = server->runner;
    } else if (shortcut == EXIT_KEY && modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT)
            && server->session_menu) {
        program = server->session_menu;
    } else if (shortcut != EXIT_KEY || modifiers != (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT)
            || !(server->exit_shortcut || server->terminal || server->launcher)) {
        return false;
    }
    device->swallowed_shortcuts |= shortcut;
    if (program) {
        enum child_kind kind = APP_CHILD;
        if (lock_shortcut) {
            if (shortcut == LOCK_KEY && server->locked && !server->sleep_veil &&
                    (!server->lock || !server->lock_acknowledged) && server->locker_pid) {
                // A foreground locker can stall before it presents a lock.
                // Revoke its private client before asking the reaper to replace it.
                if (server->lock_client) {
                    wl_client_destroy(server->lock_client);
                }
                server->locker_recovery_attempted = false;
                wlr_log(WLR_INFO, "Retrying the locker while the desktop remains hidden");
                kill(server->locker_pid, SIGKILL);
                return true;
            }
            kind = LOCKER_CHILD;
        } else if (shortcut == LAUNCHER_KEY) {
            kind = LAUNCHER_CHILD;
        } else if (shortcut == EXIT_KEY) {
            kind = SESSION_MENU_CHILD;
        }
        start_child(server, program, kind);
    } else if (server->desktop_session && !server->exit_shortcut) {
        wlr_log(WLR_INFO, "Session menu unavailable; use the desktop session's Log Out action");
    } else {
        wl_display_terminate(server->display);
    }
    return true;
}

static bool super_launcher_released(struct device *device, const struct wlr_keyboard_key_event *event) {
    struct server *server = device->server;
    if (!server->super_launcher_shortcut || !server->launcher || server->locked) return false;
    // A registered modifier-only shortcut on Meta (plasmashell's launcher) answers the tap instead.
    if (kglobalaccel_host_holds_modifier_only(server->kglobalaccel, KGLOBALACCEL_MOD_LOGO)) {
        server->super_tap_device = NULL;
        return false;
    }

    if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        const bool tapped = server->super_tap_device == device && server->super_tap_key == event->keycode;
        if (tapped) server->super_tap_device = NULL;
        return tapped;
    }

    const bool another_press = server->super_tap_device != NULL;
    server->super_tap_device = NULL;
    if (another_press || (event->keycode != KEY_LEFTMETA && event->keycode != KEY_RIGHTMETA)) {
        return false;
    }

    struct device *other;
    wl_list_for_each(other, &server->devices, link) {
        if (other->handle->type != WLR_INPUT_DEVICE_KEYBOARD) continue;
        struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(other->handle);
        for (size_t i = 0; i < keyboard->num_keycodes; i++) {
            if (other != device || keyboard->keycodes[i] != event->keycode) return false;
        }
    }
    server->super_tap_device = device;
    server->super_tap_key = event->keycode;
    return false;
}

// MYTOP_KEY_TRACE=1 logs every key event the backend delivers. It records what
// is typed, so it is off unless asked for and is meant for diagnosis only.
static bool key_trace_enabled(void) {
    static int state = -1;
    if (state < 0) {
        const char *value = getenv("MYTOP_KEY_TRACE");
        state = value && *value && strcmp(value, "0") ? 1 : 0;
    }
    return state;
}

// Hands a key to the global shortcut host when it holds a grab for it. Runs
// after the compositor's own accelerators, so those cannot be taken over.
static bool global_shortcut_key(struct device *device, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    struct server *server = device->server;
    const bool protocol_host = global_shortcuts_has_host(server->global_shortcuts);
    const bool bus_host = kglobalaccel_host_active(server->kglobalaccel);
    if ((!protocol_host && !bus_host) || !keyboard->keymap || !keyboard->xkb_state) {
        if (key_trace_enabled()) {
            wlr_log(WLR_INFO, "Key trace: keycode %u not offered to shortcut hosts (protocol host %d, bus host %d, "
                "keymap %d)", event->keycode, protocol_host, bus_host, keyboard->keymap != NULL);
        }
        return false;
    }
    const xkb_keycode_t code = event->keycode + 8;
    const xkb_layout_index_t layout = xkb_state_key_get_layout(keyboard->xkb_state, code);
    const xkb_keysym_t *symbols = NULL;
    const int count = xkb_keymap_key_get_syms_by_level(keyboard->keymap, code, layout, 0, &symbols);
    uint32_t keysym = count > 0 ? symbols[0] : 0;
    const uint32_t held = wlr_keyboard_get_modifiers(keyboard);
    // QXkbCommon::lookupLatinKeysym: with Ctrl, Alt or Meta held on a non-latin layout, the first other layout
    // with a latin symbol on this key names the shortcut, so Meta+Alt+K still switches from a Cyrillic layout.
    if (keysym > 0xff && !kglobalaccel_qt_key_from_keysym(keysym)
            && (held & (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT | WLR_MODIFIER_LOGO))) {
        const xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(keyboard->keymap, code);
        for (xkb_layout_index_t other = 0; other < layouts; other++) {
            const xkb_keysym_t *latin = NULL;
            if (other != layout && xkb_keymap_key_get_syms_by_level(keyboard->keymap, code, other, 0, &latin) == 1
                    && latin[0] <= 0xff) {
                keysym = latin[0];
                break;
            }
        }
    }
    uint32_t modifiers = 0;
    if (held & WLR_MODIFIER_SHIFT) modifiers |= MYTOP_GLOBAL_SHORTCUTS_V1_MODIFIER_SHIFT;
    if (held & WLR_MODIFIER_CTRL) modifiers |= MYTOP_GLOBAL_SHORTCUTS_V1_MODIFIER_CTRL;
    if (held & WLR_MODIFIER_ALT) modifiers |= MYTOP_GLOBAL_SHORTCUTS_V1_MODIFIER_ALT;
    if (held & WLR_MODIFIER_LOGO) modifiers |= MYTOP_GLOBAL_SHORTCUTS_V1_MODIFIER_LOGO;
    const bool pressed = event->state == WL_KEYBOARD_KEY_STATE_PRESSED;
    if (protocol_host && global_shortcuts_key(server->global_shortcuts, event->time_msec, event->keycode, keysym,
            modifiers, pressed)) {
        return true;
    }
    // The bus host uses the same modifier bit values as the protocol.
    return bus_host && kglobalaccel_host_key(server->kglobalaccel, event->time_msec, event->keycode, keysym,
        modifiers, pressed);
}

static void keyboard_key_deliver(struct wl_listener *listener, void *data) {
    struct device *device = wl_container_of(listener, device, key);
    note_input_activity(device->server);
    device->server->last_input_touch = false;
    struct wlr_keyboard_key_event *event = data;
    struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(device->handle);
    if (key_trace_enabled()) {
        wlr_log(WLR_INFO, "Key trace: keycode %u %s modifiers 0x%x locked=%d", event->keycode,
            event->state == WL_KEYBOARD_KEY_STATE_PRESSED ? "pressed" : "released",
            wlr_keyboard_get_modifiers(keyboard), device->server->locked);
    }
    // Shortcuts can change focus, so the new client needs this keyboard's state.
    wlr_seat_set_keyboard(device->server->seat, keyboard);
    struct server *server = device->server;
    if (event->state == WL_KEYBOARD_KEY_STATE_PRESSED && event->keycode != KEY_LEFTMETA
            && event->keycode != KEY_RIGHTMETA && event->keycode != KEY_LEFTSHIFT && event->keycode != KEY_RIGHTSHIFT
            && event->keycode != KEY_LEFTCTRL && event->keycode != KEY_RIGHTCTRL && event->keycode != KEY_LEFTALT
            && event->keycode != KEY_RIGHTALT) {
        // Any other key, even one the compositor keeps (Meta+Left), means Meta was not tapped alone.
        kglobalaccel_host_cancel_modifier_only(server->kglobalaccel);
    }
    if (prompt_key(server, keyboard, event)) return;
    if (shot_pick_handle_key(server, keyboard, event)) return;
    if (window_menu_handle_key(server, keyboard, event)) return;
    if (tile_editor_handle_key(server, keyboard, event)) return;
    if (overview_key_event(device, keyboard, event)) return;
    if (server->switcher_device && (server->switcher_device != device
            || (event->state == WL_KEYBOARD_KEY_STATE_PRESSED && event->keycode != KEY_TAB
            && event->keycode != KEY_GRAVE && event->keycode != KEY_LEFTMETA && event->keycode != KEY_RIGHTMETA
            && event->keycode != KEY_LEFTSHIFT && event->keycode != KEY_RIGHTSHIFT
            && event->keycode != KEY_LEFTALT && event->keycode != KEY_RIGHTALT))) {
        const bool cancel_key = event->keycode == KEY_ESC && event->state == WL_KEYBOARD_KEY_STATE_PRESSED;
        cancel_switcher(server);
        if (cancel_key) {
            device->swallowed_shortcuts |= LOCK_KEY;
            return;
        }
    }
    const bool launch = super_launcher_released(device, event);
    if (switching_shortcut(device, keyboard, event) || keyboard_shortcut(device, keyboard, event)
            || a11y_key(device, keyboard, event) || global_shortcut_key(device, keyboard, event)) {
        return;
    }
    // fcitx5 or ibus holding the keyboard get the key instead of the window (tracker #1017, piece G).
    if (!input_method_take_key(server, keyboard, event)) {
        wlr_seat_keyboard_notify_key(device->server->seat, event->time_msec, event->keycode, event->state);
    }
    xwayland_listen_set_client(server->xwayland_listen, xwayland_client(server));   // piece K, K25
    xwayland_listen_key(server->xwayland_listen, keyboard, event->time_msec, event->keycode,
        event->state == WL_KEYBOARD_KEY_STATE_PRESSED, xwayland_sharing_allowed(server));
    if (launch) start_child(device->server, device->server->launcher, LAUNCHER_CHILD);
}

// Lock and modifier state for Plasma's keyboard indicator, from the seat's keyboard.
static void update_keystate(struct server *server) {
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
    if (!server->keystate || !keyboard || !keyboard->keymap) return;
    struct kde_keystate_masks masks;
    kde_keystate_masks_from_keymap(&masks, keyboard->keymap);
    struct kde_keystate_state state;
    kde_keystate_from_mods(&state, &masks, keyboard->modifiers.depressed, keyboard->modifiers.latched,
        keyboard->modifiers.locked, keyboard->leds & WLR_LED_SCROLL_LOCK);
    kde_keystate_update(server->keystate, &state);
}

static bool keystate_may_see_pressed(void *data, const struct wl_client *client) {
    return client && private_shell_client(data) == client;
}

// KWin has one keyboard state for the seat: every keyboard carries the current layout and the lock keys.
static void sync_keyboards(struct server *server, struct wlr_keyboard *source) {
    const uint32_t locked = keyboard_layouts_locked(server->keyboard_layouts);
    const uint32_t group = keyboard_layouts_current(server->keyboard_layouts);
    server->syncing_keyboards = true;
    struct device *device;
    wl_list_for_each(device, &server->devices, link) {
        if (device->host_keymap || device->handle->type != WLR_INPUT_DEVICE_KEYBOARD) continue;
        struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(device->handle);
        if (keyboard == source || (keyboard->modifiers.locked == locked && keyboard->modifiers.group == group)) {
            continue;
        }
        wlr_keyboard_notify_modifiers(keyboard, keyboard->modifiers.depressed, keyboard->modifiers.latched,
            locked, group);
    }
    server->syncing_keyboards = false;
    struct wlr_keyboard *seat_keyboard = wlr_seat_get_keyboard(server->seat);
    if (seat_keyboard) wlr_seat_keyboard_notify_modifiers(server->seat, &seat_keyboard->modifiers);
    update_keystate(server);
}

static void keyboard_layout_changed(void *data, uint32_t index, bool announce) {
    struct server *server = data;
    sync_keyboards(server, NULL);
    kde_keyboard_dbus_layout_changed(server->kde_keyboard, index, announce);
}

static void apply_keyboard_a11y(struct server *server);
static void update_keyboard_a11y_masks(struct server *server);

// System Settings saved kxkbrc or kcminputrc: a new keymap, layout list or repeat rate, as KWin's reconfigure.
static void keyboard_config_changed(void *data, const char *file) {
    struct server *server = data;
    if (!strcmp(file, "kaccessrc")) {
        if (keyboard_a11y_reload(server->keyboard_a11y)) apply_keyboard_a11y(server);
        return;
    }
    if (strcmp(file, "kxkbrc") && strcmp(file, "kcminputrc")) return;
    const unsigned changed = keyboard_layouts_reload(server->keyboard_layouts);
    struct xkb_keymap *keymap = keyboard_layouts_keymap(server->keyboard_layouts);
    const struct keyboard_settings *settings = keyboard_layouts_settings(server->keyboard_layouts);
    if ((changed & (KEYBOARD_RELOAD_KEYMAP | KEYBOARD_RELOAD_REPEAT)) && keymap && settings) {
        server->syncing_keyboards = true;
        struct device *device;
        wl_list_for_each(device, &server->devices, link) {
            if (device->host_keymap || device->handle->type != WLR_INPUT_DEVICE_KEYBOARD) continue;
            struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(device->handle);
            if (changed & KEYBOARD_RELOAD_KEYMAP) wlr_keyboard_set_keymap(keyboard, keymap);
            wlr_keyboard_set_repeat_info(keyboard, settings->repeat_rate, settings->repeat_delay);
        }
        server->syncing_keyboards = false;
        sync_keyboards(server, NULL);
    }
    if (changed & KEYBOARD_RELOAD_LIST) kde_keyboard_dbus_layout_list_changed(server->kde_keyboard);
    if (changed & KEYBOARD_RELOAD_KEYMAP) update_keyboard_a11y_masks(server);
}

static void next_layout_shortcut(void *data) {
    keyboard_layouts_switch_next(((struct server *)data)->keyboard_layouts);
}

static void last_used_layout_shortcut(void *data) {
    keyboard_layouts_switch_last_used(((struct server *)data)->keyboard_layouts);
}

// KeyboardLayout::init: KWin's own component, listed in System Settings > Shortcuts.
static void register_layout_shortcuts(struct server *server) {
    static const char component[] = "KDE Keyboard Layout Switcher";
    static const char friendly[] = "Keyboard Layout Switcher";
    const int next[] = {KGLOBALACCEL_QT_META | KGLOBALACCEL_QT_ALT | 'K'};
    const int last_used[] = {KGLOBALACCEL_QT_META | KGLOBALACCEL_QT_ALT | 'L'};
    if (!kglobalaccel_host_add_internal(server->kglobalaccel, component, friendly, "Switch to Next Keyboard Layout",
            "Switch to Next Keyboard Layout", next, 1, next_layout_shortcut, server)
            || !kglobalaccel_host_add_internal(server->kglobalaccel, component, friendly,
                "Switch to Last-Used Keyboard Layout", "Switch to Last-Used Keyboard Layout", last_used, 1,
                last_used_layout_shortcut, server)) {
        wlr_log(WLR_INFO, "Keyboard layout shortcuts unavailable without the shortcut service");
    }
}

// The xkb bits sticky keys manages: Shift, Control, Mod1, Mod4 and Mod5 of the seat's keymap.
static void update_keyboard_a11y_masks(struct server *server) {
    struct xkb_keymap *keymap = keyboard_layouts_keymap(server->keyboard_layouts);
    static const char *const names[KEYBOARD_A11Y_MODIFIERS] = {
        XKB_MOD_NAME_SHIFT, XKB_MOD_NAME_CTRL, XKB_MOD_NAME_ALT, XKB_MOD_NAME_LOGO, "Mod5"};
    uint32_t masks[KEYBOARD_A11Y_MODIFIERS] = {0};
    for (int m = 0; keymap && m < KEYBOARD_A11Y_MODIFIERS; m++) {
        const xkb_mod_index_t index = xkb_keymap_mod_get_index(keymap, names[m]);
        if (index != XKB_MOD_INVALID && index < 32) masks[m] = 1u << index;
    }
    keyboard_a11y_set_masks(server->keyboard_a11y, masks);
}

// Gives every keyboard the modifiers sticky keys latched or locked.
static void apply_keyboard_a11y(struct server *server) {
    const uint32_t managed = keyboard_a11y_managed(server->keyboard_a11y);
    const uint32_t latched = keyboard_a11y_latched(server->keyboard_a11y);
    const uint32_t locked = keyboard_a11y_locked(server->keyboard_a11y);
    server->syncing_keyboards = true;
    struct device *device;
    wl_list_for_each(device, &server->devices, link) {
        if (device->host_keymap || device->handle->type != WLR_INPUT_DEVICE_KEYBOARD) continue;
        struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(device->handle);
        const uint32_t new_latched = (keyboard->modifiers.latched & ~managed) | latched;
        const uint32_t new_locked = (keyboard->modifiers.locked & ~managed) | locked;
        if (new_latched == keyboard->modifiers.latched && new_locked == keyboard->modifiers.locked) continue;
        wlr_keyboard_notify_modifiers(keyboard, keyboard->modifiers.depressed, new_latched, new_locked,
            keyboard->modifiers.group);
    }
    server->syncing_keyboards = false;
    struct wlr_keyboard *seat_keyboard = wlr_seat_get_keyboard(server->seat);
    if (seat_keyboard) {
        if (!server->hosted_headless) keyboard_layouts_keyboard_state(server->keyboard_layouts,
            seat_keyboard->modifiers.locked, seat_keyboard->modifiers.group);
        wlr_seat_keyboard_notify_modifiers(server->seat, &seat_keyboard->modifiers);
    }
    update_keystate(server);
}

// After a click: the client has had the button with the latched modifiers, now they are used up.
static void keyboard_a11y_idle(void *data) {
    apply_keyboard_a11y(data);
}

// Which modifier a key is for sticky keys, from its symbol (StickyKeysFilter's Qt keys).
static int a11y_modifier_for_key(struct wlr_keyboard *keyboard, uint32_t keycode) {
    if (!keyboard->keymap || !keyboard->xkb_state) return KEYBOARD_A11Y_NOT_MODIFIER;
    const xkb_keycode_t code = keycode + 8;
    const xkb_layout_index_t layout = xkb_state_key_get_layout(keyboard->xkb_state, code);
    const xkb_keysym_t *symbols = NULL;
    if (layout == XKB_LAYOUT_INVALID
            || xkb_keymap_key_get_syms_by_level(keyboard->keymap, code, layout, 0, &symbols) < 1) {
        return KEYBOARD_A11Y_NOT_MODIFIER;
    }
    switch (symbols[0]) {
    case XKB_KEY_Shift_L: case XKB_KEY_Shift_R: return KEYBOARD_A11Y_SHIFT;
    case XKB_KEY_Control_L: case XKB_KEY_Control_R: return KEYBOARD_A11Y_CONTROL;
    case XKB_KEY_Alt_L: case XKB_KEY_Alt_R: return KEYBOARD_A11Y_ALT;
    case XKB_KEY_Super_L: case XKB_KEY_Super_R: case XKB_KEY_Meta_L: case XKB_KEY_Meta_R: return KEYBOARD_A11Y_META;
    case XKB_KEY_ISO_Level3_Shift: return KEYBOARD_A11Y_ALTGR;
    default: return KEYBOARD_A11Y_NOT_MODIFIER;
    }
}

// Accessibility keys come first, as KWin's input filters: bounce keys can drop a key, sticky keys latch and lock.
static void keyboard_key(struct wl_listener *listener, void *data) {
    struct device *device = wl_container_of(listener, device, key);
    struct wlr_keyboard_key_event *event = data;
    struct server *server = device->server;
    struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(device->handle);
    // The Android host owns the layout and accessibility state of its virtual keyboards.
    if (device->host_keymap) { keyboard_key_deliver(listener, data); return; }
    const unsigned a11y = keyboard_a11y_key(server->keyboard_a11y, event->keycode,
        a11y_modifier_for_key(keyboard, event->keycode), event->state == WL_KEYBOARD_KEY_STATE_PRESSED,
        event->time_msec);
    if (a11y & KEYBOARD_A11Y_REJECT) {
        // wlroots applies the key to the keyboard's state after this listener; a dropped key must not count.
        event->update_state = false;
        return;
    }
    keyboard_key_deliver(listener, data);
    if (a11y & KEYBOARD_A11Y_CHANGED) apply_keyboard_a11y(server);
}

static void keyboard_modifiers(struct wl_listener *listener, void *data) {
    (void)data;
    struct device *device = wl_container_of(listener, device, modifiers);
    if (device->server->syncing_keyboards) return;
    struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(device->handle);
    // A group toggle option or a lock key on this keyboard counts for all of them.
    if (!device->host_keymap && keyboard_layouts_keyboard_state(device->server->keyboard_layouts, keyboard->modifiers.locked,
            keyboard->modifiers.group)) {
        sync_keyboards(device->server, keyboard);
    }
    wlr_seat_set_keyboard(device->server->seat, keyboard);
    wlr_seat_keyboard_notify_modifiers(device->server->seat, &keyboard->modifiers);
    input_method_grab_modifiers(device->server, keyboard);
    update_keystate(device->server);
    // Releasing the key that opened the switcher (Alt or Meta) picks the selected window.
    const uint32_t held = device->server->switcher_modifier ? device->server->switcher_modifier : WLR_MODIFIER_ALT;
    if (device->server->switcher_device == device && !(wlr_keyboard_get_modifiers(keyboard) & held)) {
        commit_switcher(device->server);
    }
}

static void attach_touch_device(struct device *device);
static void detach_touch_device(struct device *device);

static void device_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct device *device = wl_container_of(listener, device, destroy);
    if (device->server->super_tap_device == device) device->server->super_tap_device = NULL;
    if (device->server->switcher_device == device) cancel_switcher(device->server);
    if (device->server->volume_repeat_device == device) stop_volume_repeat(device->server);
    if (device->handle->type == WLR_INPUT_DEVICE_KEYBOARD) {
        wl_list_remove(&device->key.link);
        wl_list_remove(&device->modifiers.link);
        // A shortcut key held on this keyboard is never going to be released by it (tracker #1040, item 04).
        const uint32_t now = (uint32_t)activity_clock_ms();
        global_shortcuts_release_all(device->server->global_shortcuts, now);
        kglobalaccel_host_release_all(device->server->kglobalaccel, now);
    } else if (device->handle->type == WLR_INPUT_DEVICE_TOUCH) {
        detach_touch_device(device);
    } else {
        finish_window_grab(device->server);
    }
    kwin_input_devices_remove(device->server->input_devices, device->handle);
    wl_list_remove(&device->link);
    wl_list_remove(&device->destroy.link);
    update_seat_devices(device->server);
    free(device);
}

static bool output_is_internal_panel(const struct wlr_output *handle) {
    static const char *const prefixes[] = {"eDP", "LVDS", "DSI"};
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        if (strncmp(handle->name, prefixes[i], strlen(prefixes[i])) == 0) {
            return true;
        }
    }
    return false;
}

static bool lid_is_closed(const struct server *server) {
    const struct tablet_switch *tablet_switch;
    wl_list_for_each(tablet_switch, &server->tablet_switches, link) {
        if (tablet_switch->lid_closed) {
            return true;
        }
    }
    return false;
}

// Docked use: with the lid closed and another display in use, the built-in
// panel is switched off and its windows move to the other display. Opening the
// lid, or unplugging the last other display, brings it back where it was. With
// no other display the lid does nothing here; suspend belongs to Power Devil.
static void apply_lid_policy(struct server *server) {
    bool external = false;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (!output_is_internal_panel(output->handle) && (output->handle->enabled || output->dpms_off)
                && wlr_output_layout_get(server->layout, output->handle)) {
            external = true;
        }
    }
    const bool want_off = external && lid_is_closed(server);
    wl_list_for_each(output, &server->outputs, link) {
        if (!output_is_internal_panel(output->handle)) {
            continue;
        }
        struct wlr_output *handle = output->handle;
        if (want_off && !output->lid_disabled && (handle->enabled || output->dpms_off)
                && wlr_output_layout_get(server->layout, handle)) {
            struct wlr_box box;
            wlr_output_layout_get_box(server->layout, handle, &box);
            output->lid_x = box.x;
            output->lid_y = box.y;
            if (!configure_output(handle, false, server->output_scale, NULL)) {
                wlr_log(WLR_ERROR, "Could not switch off %s for the closed lid", handle->name);
                continue;
            }
            output->dpms_off = false;
            output->lid_disabled = true;
            wlr_output_layout_remove(server->layout, handle);
            wlr_log(WLR_INFO, "Lid closed with another display in use: %s switched off", handle->name);
            output_arrangement_applied(output);
            if (server->dpms) {
                dpms_output_changed(server->dpms, output);
            }
        } else if (!want_off && output->lid_disabled) {
            output->lid_disabled = false;
            const struct output_settings *settings = output_config_lookup(server->output_config, handle->name);
            if (!configure_output(handle, !server->locked, default_scale_for(server, handle), settings)) {
                wlr_log(WLR_ERROR, "Could not switch %s back on", handle->name);
                continue;
            }
            output->deferred_enable = server->locked;
            if (output_management_attach(server, handle, output->lid_x, output->lid_y)) {
                wlr_log(WLR_INFO, "Lid open or no other display: %s switched back on", handle->name);
                output_arrangement_applied(output);
            }
        }
    }
}

static void tablet_switch_toggled(struct wl_listener *listener, void *data) {
    struct tablet_switch *tablet_switch = wl_container_of(listener, tablet_switch, toggle);
    const struct wlr_switch_toggle_event *event = data;
    if (event->switch_type == WLR_SWITCH_TYPE_LID) {
        tablet_switch->lid_closed = event->switch_state == WLR_SWITCH_STATE_ON;
        apply_lid_policy(tablet_switch->server);
        return;
    }
    if (event->switch_type != WLR_SWITCH_TYPE_TABLET_MODE) {
        return;
    }
    tablet_switch->reported = true;
    tablet_switch->on = event->switch_state == WLR_SWITCH_STATE_ON;
    update_form_factor_inputs(tablet_switch->server);
}

static void tablet_switch_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct tablet_switch *tablet_switch = wl_container_of(listener, tablet_switch, destroy);
    struct server *server = tablet_switch->server;
    wl_list_remove(&tablet_switch->toggle.link);
    wl_list_remove(&tablet_switch->destroy.link);
    wl_list_remove(&tablet_switch->link);
    free(tablet_switch);
    update_form_factor_inputs(server);
    apply_lid_policy(server);
}

static void add_pen_tablet(struct server *server, struct wlr_input_device *handle);

static void add_input(struct server *server, struct wlr_input_device *handle, bool host_keymap) {
    if (handle->type == WLR_INPUT_DEVICE_SWITCH) {
        struct tablet_switch *tablet_switch = calloc(1, sizeof(*tablet_switch));
        if (tablet_switch) {
            tablet_switch->server = server;
            wl_list_insert(&server->tablet_switches, &tablet_switch->link);
            listen_wayland(&wlr_switch_from_input_device(handle)->events.toggle,
                &tablet_switch->toggle, tablet_switch_toggled);
            listen_wayland(&handle->events.destroy, &tablet_switch->destroy, tablet_switch_destroyed);
#ifdef MYTOP_HAVE_LIBINPUT
            // A device that has a tablet-mode switch counts from the start, as
            // "off" until it reports otherwise, so a detachable keyboard that
            // is attached at login does not wait for its first toggle.
            if (wlr_input_device_is_libinput(handle)) {
                struct libinput_device *native = wlr_libinput_get_device_handle(handle);
                if (native && libinput_device_switch_has_switch(native, LIBINPUT_SWITCH_TABLET_MODE) > 0) {
                    tablet_switch->reported = true;
                    update_form_factor_inputs(server);
                }
            }
#endif
        }
        return;
    }
    if (handle->type == WLR_INPUT_DEVICE_TABLET) {
        add_pen_tablet(server, handle);
        return;
    }
    if (handle->type != WLR_INPUT_DEVICE_KEYBOARD && handle->type != WLR_INPUT_DEVICE_POINTER
            && handle->type != WLR_INPUT_DEVICE_TOUCH) {
        return;
    }
    struct device *device = calloc(1, sizeof(*device));
    if (!device) {
        return;
    }
    device->server = server;
    device->handle = handle;
    device->host_keymap = host_keymap;
    kwin_input_devices_add_wlr(server->input_devices, handle);
    if (handle->type == WLR_INPUT_DEVICE_POINTER) {
        wlr_cursor_attach_input_device(server->cursor, handle);
    } else if (handle->type == WLR_INPUT_DEVICE_TOUCH) {
        attach_touch_device(device);
    } else {
        struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(handle);
        // The seat's keymap from kxkbrc (keyboard_layouts.c); the code below is the fallback without it.
        struct xkb_keymap *seat_keymap = keyboard_layouts_keymap(server->keyboard_layouts);
        struct xkb_context *context = seat_keymap ? NULL : xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        struct xkb_keymap *keymap = seat_keymap ? xkb_keymap_ref(seat_keymap) : context
            ? xkb_keymap_new_from_names(context, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
        if (context && !keymap) {
            const struct xkb_rule_names fallback = {
                .rules = "evdev", .model = "pc105", .layout = "us",
                .variant = "", .options = "",
            };
            wlr_log(WLR_ERROR, "Invalid XKB settings for %s; trying the US layout", handle->name);
            keymap = xkb_keymap_new_from_names(context, &fallback, XKB_KEYMAP_COMPILE_NO_FLAGS);
        }
        bool configured = keymap && wlr_keyboard_set_keymap(keyboard, keymap);
        xkb_keymap_unref(keymap);
        xkb_context_unref(context);
        if (!configured) {
            wlr_log(WLR_ERROR, "Could not configure keyboard %s", handle->name);
            kwin_input_devices_remove(server->input_devices, handle);
            free(device);
            return;
        }
        const struct keyboard_settings *keyboard_settings = keyboard_layouts_settings(server->keyboard_layouts);
        if (keyboard_settings && !host_keymap) {
            wlr_keyboard_set_repeat_info(keyboard, keyboard_settings->repeat_rate, keyboard_settings->repeat_delay);
            wlr_keyboard_notify_modifiers(keyboard, 0, 0, keyboard_layouts_locked(server->keyboard_layouts),
                keyboard_layouts_current(server->keyboard_layouts));
        } else {
            wlr_keyboard_set_repeat_info(keyboard, server->keyboard_repeat_rate, server->keyboard_repeat_delay);
        }
        listen_wayland(&keyboard->events.key, &device->key, keyboard_key);
        listen_wayland(&keyboard->events.modifiers, &device->modifiers, keyboard_modifiers);
    }
    wl_list_insert(&server->devices, &device->link);
    listen_wayland(&handle->events.destroy, &device->destroy, device_destroy);
    update_seat_devices(server);
}

static void new_input(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_input);
    add_input(server, data, false);
}

static void new_host_pointer(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_host_pointer);
    struct wlr_virtual_pointer_v1_new_pointer_event *event = data;
    if (event->suggested_seat && event->suggested_seat != server->seat) return;
    // Android supplies global absolute coordinates for the complete layout.
    // A per-output pointer is not part of this host contract.
    if (event->suggested_output) return;
    add_input(server, &event->new_pointer->pointer.base, false);
}

static void new_host_keyboard(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_host_keyboard);
    struct wlr_virtual_keyboard_v1 *keyboard = data;
    if (keyboard->seat != server->seat) return;
    // wlroots enforces the client's own keymap before accepting its key events;
    // do not overwrite either the chosen layout or the separate text keyboard.
    add_input(server, &keyboard->keyboard.base, true);
}

static struct focus_target *surface_target(struct server *server, double lx, double ly,
        struct wlr_surface **surface, struct wlr_scene_node **hit_node, double *sx, double *sy) {
    // The drag preview is display-only. Hit-test the regular layers beneath it.
    struct wlr_scene_node *node = NULL;
    int top = server->locked ? LOCK : OVERLAY;
    int bottom = server->locked ? LOCK : BACKGROUND;
    for (int layer = top; layer >= bottom && !node; layer--) {
        node = wlr_scene_node_at(&server->layers[layer]->node, lx, ly, sx, sy);
    }
    if (!node || node->type != WLR_SCENE_NODE_BUFFER) {
        return NULL;
    }
    struct wlr_scene_surface *hit = wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
    if (!hit) {
        return NULL;
    }
    *surface = hit->surface;
    if (hit_node) {
        *hit_node = node;
    }
    struct wlr_scene_tree *tree = node->parent;
    while (tree && !tree->node.data) {
        tree = tree->node.parent;
    }
    return tree ? tree->node.data : NULL;
}

static struct focus_target *pointer_target(struct server *server, struct wlr_surface **surface,
        double *sx, double *sy) {
    return surface_target(server, server->cursor->x, server->cursor->y, surface, NULL, sx, sy);
}

static struct touch_contact *find_touch(struct device *device, int32_t device_id) {
    struct touch_contact *contact;
    wl_list_for_each(contact, &device->server->touch_contacts, link) {
        if (contact->device == device && contact->device_id == device_id) {
            return contact;
        }
    }
    return NULL;
}

static void forget_touch(struct touch_contact *contact) {
    wl_list_remove(&contact->node_destroy.link);
    wl_list_remove(&contact->surface_unmap.link);
    wl_list_remove(&contact->link);
    free(contact);
}

static void cancel_touch(struct touch_contact *contact) {
    struct server *server = contact->device->server;
    struct wlr_touch_point *point = wlr_seat_touch_get_point(server->seat, contact->seat_id);
    struct wlr_seat_client *client = point ? point->client : NULL;
    forget_touch(contact);
    if (client) {
        // Wayland cancellation ends every contact for this client, including on other devices.
        wlr_seat_touch_notify_cancel(server->seat, client);
    }
    struct touch_contact *current, *next;
    wl_list_for_each_safe(current, next, &server->touch_contacts, link) {
        if (!wlr_seat_touch_get_point(server->seat, current->seat_id)) {
            forget_touch(current);
        }
    }
}

static void cancel_touches(struct server *server) {
    while (!wl_list_empty(&server->touch_contacts)) {
        struct touch_contact *contact = wl_container_of(server->touch_contacts.next, contact, link);
        cancel_touch(contact);
    }
    if (server->seat) {
        wlr_seat_touch_end_grab(server->seat);
    }
}

static void cancel_window_touches(struct window *window) {
    // One cancellation can remove several contacts for the same seat client.
    for (;;) {
        struct touch_contact *owned = NULL, *contact;
        wl_list_for_each(contact, &window->server->touch_contacts, link) {
            for (struct wlr_scene_tree *tree = contact->node->parent; tree; tree = tree->node.parent) {
                if (tree == window->tree) {
                    owned = contact;
                    break;
                }
            }
            if (owned) break;
        }
        if (!owned) return;
        cancel_touch(owned);
    }
}

static void touch_node_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct touch_contact *contact = wl_container_of(listener, contact, node_destroy);
    cancel_touch(contact);
}

static void touch_surface_unmapped(struct wl_listener *listener, void *data) {
    (void)data;
    struct touch_contact *contact = wl_container_of(listener, contact, surface_unmap);
    cancel_touch(contact);
}

// The display a touchscreen or pen tablet belongs to: the one udev names, the
// --touch-output choice (touchscreens), or, as KWin's applyScreenToDevice does
// for both, the display whose size matches or the built-in panel for a built-in
// device. NULL means the whole layout.
static struct output *absolute_device_output(struct server *server, struct wlr_input_device *handle,
        const char **wanted_name) {
    const char *name = NULL;
    if (handle->type == WLR_INPUT_DEVICE_TOUCH) {
        name = wlr_touch_from_input_device(handle)->output_name;
        if (!name || !*name) {
            name = server->touch_output;
        }
    }
    *wanted_name = name && *name ? name : NULL;
    struct output *output;
    if (*wanted_name) {
        wl_list_for_each(output, &server->outputs, link) {
            if (output->handle->enabled && strcmp(output->handle->name, name) == 0) {
                return output;
            }
        }
        return NULL;
    }
    bool external = false, has_size = false;
    double width_mm = 0, height_mm = 0;
#ifdef MYTOP_HAVE_LIBINPUT
    if (wlr_input_device_is_libinput(handle)) {
        struct libinput_device *native = wlr_libinput_get_device_handle(handle);
        if (native) {
            const unsigned bus = libinput_device_get_id_bustype(native);
            external = bus == 0x03 /* BUS_USB */ || bus == 0x05 /* BUS_BLUETOOTH */;
            has_size = libinput_device_get_size(native, &width_mm, &height_mm) == 0;
        }
    }
#endif
    struct input_output_candidate candidates[16];
    struct output *by_index[16];
    size_t count = 0;
    wl_list_for_each(output, &server->outputs, link) {
        if (count == sizeof(candidates) / sizeof(candidates[0])) break;
        candidates[count] = (struct input_output_candidate){
            .enabled = output->handle->enabled,
            .internal = output_is_internal_panel(output->handle),
            .phys_width_mm = output->handle->phys_width,
            .phys_height_mm = output->handle->phys_height,
        };
        by_index[count++] = output;
    }
    const int picked = input_touch_output_pick(candidates, count, external, has_size, width_mm, height_mm);
    return picked >= 0 ? by_index[picked] : NULL;
}

// A touch or pen point (0..1 on the device) in layout coordinates, turned with
// the display's rotation as KWin's devicePointToGlobalPosition does for both.
static bool absolute_layout_coordinates(struct server *server, struct wlr_input_device *handle,
        bool *output_unavailable, double x, double y, double *lx, double *ly) {
    if (!(x >= 0 && x <= 1 && y >= 0 && y <= 1)) {
        return false;
    }
    if (wlr_input_device_is_wl(handle)) {
        // wlroots 0.19's nested Wayland backend discards which host output was touched.
        if (wl_list_length(&server->outputs) > 1) {
            return false;
        }
    } else {
        const char *name = NULL;
        struct output *output = absolute_device_output(server, handle, &name);
        if (output) {
            *output_unavailable = false;
            // The touchscreen reports points in the panel's own orientation; turn
            // them with the display's rotation, as KWin does.
            double u, v;
            input_transform_point(output->handle->transform, x, y, &u, &v);
            struct wlr_box box;
            wlr_output_layout_get_box(server->layout, output->handle, &box);
            *lx = box.x + (u >= 1 ? box.width - 0.5 : u * box.width);
            *ly = box.y + (v >= 1 ? box.height - 0.5 : v * box.height);
            return box.width > 0 && box.height > 0;
        }
        if (name) {
            if (!*output_unavailable) {
                *output_unavailable = true;
                wlr_log(WLR_INFO, "Touch input is waiting for enabled display %s", name);
            }
            return false;
        }
    }
    wlr_cursor_absolute_to_layout_coords(server->cursor, handle, x, y, lx, ly);
    return isfinite(*lx) && isfinite(*ly);
}

static bool touch_layout_coordinates(struct device *device, double x, double y, double *lx, double *ly) {
    return absolute_layout_coordinates(device->server, device->handle, &device->touch_output_unavailable,
        x, y, lx, ly);
}

static void focus_input_target(struct server *server, struct focus_target *target,
        struct wlr_surface *surface) {
    if (server->locked) {
        if (surface) {
            focus_lock_surface(server, wlr_surface_get_root_surface(surface));
        }
    } else if (target && target->window) {
        focus_window(server, target->window);
    } else if (target && target->layer && !exclusive_layer(server)
            && target->layer->handle->current.keyboard_interactive
                == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND) {
        focus_layer(server, target->layer);
    }
}

static void pen_forget_node(struct pen_tool *pen) {
    if (pen->node) {
        wl_list_remove(&pen->node_destroy.link);
        pen->node = NULL;
    }
}

static void pen_node_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct pen_tool *pen = wl_container_of(listener, pen, node_destroy);
    pen_forget_node(pen);
}

static void pen_tool_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct pen_tool *pen = wl_container_of(listener, pen, tool_destroy);
    pen_forget_node(pen);
    wl_list_remove(&pen->tool_destroy.link);
    wl_list_remove(&pen->set_cursor.link);
    free(pen);
}

// The client under the pen may set the pen's cursor image, as it can the pointer's.
static bool client_has_pen(const struct wlr_tablet_v2_tablet_tool *tool, const struct wlr_seat_client *seat_client) {
    return tool && tool->focused_surface && seat_client
        && seat_client->client == wl_resource_get_client(tool->focused_surface->resource);
}

static void pen_set_cursor(struct wl_listener *listener, void *data) {
    struct pen_tool *pen = wl_container_of(listener, pen, set_cursor);
    const struct wlr_tablet_v2_event_cursor *event = data;
    if (client_has_pen(pen->v2, event->seat_client)) {
        wlr_cursor_set_surface(pen->server->cursor, event->surface, event->hotspot_x, event->hotspot_y);
    }
}

static struct pen_tool *pen_tool_for(struct pen_tablet *tablet, struct wlr_tablet_tool *tool) {
    struct pen_tool *pen = tool->data;
    if (!pen) {
        pen = calloc(1, sizeof(*pen));
        if (!pen) {
            return NULL;
        }
        pen->server = tablet->server;
        pen->v2 = wlr_tablet_tool_create(tablet->server->tablet_manager, tablet->server->seat, tool);
        if (!pen->v2) {
            free(pen);
            return NULL;
        }
        tool->data = pen;
        listen_wayland(&tool->events.destroy, &pen->tool_destroy, pen_tool_destroyed);
        listen_wayland(&pen->v2->events.set_cursor, &pen->set_cursor, pen_set_cursor);
    }
    pen->tablet = tablet;
    return pen;
}

// Where the pen points, and which surface takes it. While the tip is down the
// surface it went down on keeps every event, as with a pointer grab.
static void pen_moved(struct pen_tool *pen, uint32_t time_msec) {
    (void)time_msec;
    struct server *server = pen->server;
    struct pen_tablet *tablet = pen->tablet;
    double lx, ly;
    if (!absolute_layout_coordinates(server, tablet->handle, &tablet->output_unavailable, pen->x, pen->y, &lx, &ly)) {
        return;
    }
    note_input_activity(server);
    // The cursor follows a hovering pen, as KWin's tablet cursor does.
    wlr_cursor_warp_closest(server->cursor, NULL, lx, ly);
    if (pen->v2->is_down && pen->v2->focused_surface) {
        int node_x, node_y;
        if (pen->node && wlr_scene_node_coords(pen->node, &node_x, &node_y)) {
            wlr_tablet_v2_tablet_tool_notify_motion(pen->v2, lx - node_x + pen->clip_x, ly - node_y + pen->clip_y);
        }
        return;
    }
    struct wlr_surface *surface = NULL;
    struct wlr_scene_node *node = NULL;
    double sx = 0, sy = 0;
    if (!server->sleep_veil && !prompt_up(server)) {
        surface_target(server, lx, ly, &surface, &node, &sx, &sy);
    }
    // KWin hands the pen only to surfaces whose client speaks zwp_tablet_v2;
    // its pointer emulation is off unless KWIN_WAYLAND_EMULATE_TABLET is set.
    if (!surface || !node || !wlr_surface_accepts_tablet_v2(surface, tablet->v2)) {
        if (pen->v2->focused_surface) {
            wlr_tablet_v2_tablet_tool_notify_proximity_out(pen->v2);
            wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
        }
        pen_forget_node(pen);
        return;
    }
    if (pen->v2->focused_surface != surface) {
        if (pen->v2->focused_surface) {
            wlr_tablet_v2_tablet_tool_notify_proximity_out(pen->v2);
        }
        wlr_tablet_v2_tablet_tool_notify_proximity_in(pen->v2, tablet->v2, surface);
    }
    if (pen->node != node) {
        pen_forget_node(pen);
        pen->node = node;
        listen_wayland(&node->events.destroy, &pen->node_destroy, pen_node_destroyed);
    }
    int node_x = 0, node_y = 0;
    wlr_scene_node_coords(node, &node_x, &node_y);
    // Hit testing includes a scene-surface clip offset that raw node coordinates omit.
    pen->clip_x = sx - (lx - node_x);
    pen->clip_y = sy - (ly - node_y);
    wlr_tablet_v2_tablet_tool_notify_motion(pen->v2, sx, sy);
}

static void pen_axes(struct pen_tool *pen, const struct wlr_tablet_tool_axis_event *event) {
    struct wlr_tablet_v2_tablet_tool *v2 = pen->v2;
    if (!v2->focused_surface) {
        return;
    }
    const struct wlr_tablet_tool *tool = event->tool;
    if ((event->updated_axes & WLR_TABLET_TOOL_AXIS_PRESSURE) && tool->pressure) {
        wlr_tablet_v2_tablet_tool_notify_pressure(v2, event->pressure);
    }
    if ((event->updated_axes & WLR_TABLET_TOOL_AXIS_DISTANCE) && tool->distance) {
        wlr_tablet_v2_tablet_tool_notify_distance(v2, event->distance);
    }
    if ((event->updated_axes & (WLR_TABLET_TOOL_AXIS_TILT_X | WLR_TABLET_TOOL_AXIS_TILT_Y)) && tool->tilt) {
        wlr_tablet_v2_tablet_tool_notify_tilt(v2, event->tilt_x, event->tilt_y);
    }
    if ((event->updated_axes & WLR_TABLET_TOOL_AXIS_ROTATION) && tool->rotation) {
        wlr_tablet_v2_tablet_tool_notify_rotation(v2, event->rotation);
    }
    if ((event->updated_axes & WLR_TABLET_TOOL_AXIS_SLIDER) && tool->slider) {
        wlr_tablet_v2_tablet_tool_notify_slider(v2, event->slider);
    }
    if ((event->updated_axes & WLR_TABLET_TOOL_AXIS_WHEEL) && tool->wheel) {
        wlr_tablet_v2_tablet_tool_notify_wheel(v2, event->wheel_delta, 0);
    }
}

static void pen_axis(struct wl_listener *listener, void *data) {
    struct pen_tablet *tablet = wl_container_of(listener, tablet, axis);
    const struct wlr_tablet_tool_axis_event *event = data;
    struct pen_tool *pen = pen_tool_for(tablet, event->tool);
    if (!pen) return;
    if (event->updated_axes & WLR_TABLET_TOOL_AXIS_X) pen->x = event->x;
    if (event->updated_axes & WLR_TABLET_TOOL_AXIS_Y) pen->y = event->y;
    if (event->updated_axes & (WLR_TABLET_TOOL_AXIS_X | WLR_TABLET_TOOL_AXIS_Y)) {
        pen_moved(pen, event->time_msec);
    }
    pen_axes(pen, event);
}

static void pen_proximity(struct wl_listener *listener, void *data) {
    struct pen_tablet *tablet = wl_container_of(listener, tablet, proximity);
    const struct wlr_tablet_tool_proximity_event *event = data;
    struct pen_tool *pen = pen_tool_for(tablet, event->tool);
    if (!pen) return;
    if (event->state == WLR_TABLET_TOOL_PROXIMITY_OUT) {
        if (pen->v2->focused_surface) {
            wlr_tablet_v2_tablet_tool_notify_proximity_out(pen->v2);
        }
        pen_forget_node(pen);
        return;
    }
    pen->x = event->x;
    pen->y = event->y;
    pen_moved(pen, event->time_msec);
}

static void pen_tip(struct wl_listener *listener, void *data) {
    struct pen_tablet *tablet = wl_container_of(listener, tablet, tip);
    const struct wlr_tablet_tool_tip_event *event = data;
    struct pen_tool *pen = pen_tool_for(tablet, event->tool);
    if (!pen) return;
    struct server *server = tablet->server;
    if (event->state == WLR_TABLET_TOOL_TIP_UP) {
        if (pen->v2->is_down) {
            wlr_tablet_v2_tablet_tool_notify_up(pen->v2);
        }
        pen->x = event->x;
        pen->y = event->y;
        pen_moved(pen, event->time_msec);
        return;
    }
    // A pen counts as touch for the on-screen keyboard (KWin's NonMouseInput).
    server->super_tap_device = NULL;
    server->last_input_touch = true;
    pen->x = event->x;
    pen->y = event->y;
    pen_moved(pen, event->time_msec);
    if (!pen->v2->focused_surface) {
        return;
    }
    double lx, ly;
    if (absolute_layout_coordinates(server, tablet->handle, &tablet->output_unavailable, pen->x, pen->y, &lx, &ly)) {
        struct wlr_surface *surface = NULL;
        struct wlr_scene_node *node = NULL;
        double sx, sy;
        struct focus_target *target = surface_target(server, lx, ly, &surface, &node, &sx, &sy);
        focus_input_target(server, target, surface);
    }
    wlr_tablet_v2_tablet_tool_notify_down(pen->v2);
}

static void pen_button(struct wl_listener *listener, void *data) {
    struct pen_tablet *tablet = wl_container_of(listener, tablet, button);
    const struct wlr_tablet_tool_button_event *event = data;
    struct pen_tool *pen = pen_tool_for(tablet, event->tool);
    if (!pen || !pen->v2->focused_surface) return;
    note_input_activity(tablet->server);
    wlr_tablet_v2_tablet_tool_notify_button(pen->v2, event->button,
        event->state == WLR_BUTTON_PRESSED ? ZWP_TABLET_PAD_V2_BUTTON_STATE_PRESSED
            : ZWP_TABLET_PAD_V2_BUTTON_STATE_RELEASED);
}

static void pen_tablet_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct pen_tablet *tablet = wl_container_of(listener, tablet, destroy);
    wl_list_remove(&tablet->axis.link);
    wl_list_remove(&tablet->proximity.link);
    wl_list_remove(&tablet->tip.link);
    wl_list_remove(&tablet->button.link);
    wl_list_remove(&tablet->destroy.link);
    wl_list_remove(&tablet->link);
    free(tablet);
}

static void add_pen_tablet(struct server *server, struct wlr_input_device *handle) {
    if (!server->tablet_manager) {
        return;
    }
    struct pen_tablet *tablet = calloc(1, sizeof(*tablet));
    if (!tablet) {
        return;
    }
    tablet->server = server;
    tablet->handle = handle;
    tablet->v2 = wlr_tablet_create(server->tablet_manager, server->seat, handle);
    if (!tablet->v2) {
        free(tablet);
        return;
    }
    struct wlr_tablet *wlr_tablet = wlr_tablet_from_input_device(handle);
    listen_wayland(&wlr_tablet->events.axis, &tablet->axis, pen_axis);
    listen_wayland(&wlr_tablet->events.proximity, &tablet->proximity, pen_proximity);
    listen_wayland(&wlr_tablet->events.tip, &tablet->tip, pen_tip);
    listen_wayland(&wlr_tablet->events.button, &tablet->button, pen_button);
    listen_wayland(&handle->events.destroy, &tablet->destroy, pen_tablet_destroyed);
    wl_list_insert(&server->pen_tablets, &tablet->link);
}

/* Taps and swipes inside a window chooser opened by touch (a touch edge bound
 * to the window switcher opens it, touch_edges.c). A contact the chooser takes
 * never reaches a client, including on cancellation. */
static bool switcher_touch_allowed(struct server *server) {
    return !server->locked && !server->sleep_veil && !exclusive_layer(server);
}

static bool switcher_touch_begin(struct device *device, int32_t id, uint32_t time,
        double x, double y) {
    struct server *server = device->server;
    struct device *other;
    bool contested = false;
    wl_list_for_each(other, &server->devices, link) {
        if (!other->switcher_touch_active) continue;
        /* Do not consume a duplicate down for the active contact as multitouch. */
        if (other != device || other->switcher_touch_id != id)
            other->switcher_touch_invalid = true;
        contested = true;
    }
    if (contested) return true;
    if (!switcher_touch_allowed(server)) return false;
    const bool picking = server->switcher_touch_output != NULL;
    if (!picking) return false;
    if (server->switcher_device != device) return true;
    device->switcher_touch_active = true;
    device->switcher_touch_invalid = false;
    device->switcher_touch_moved = false;
    device->switcher_touch_picking = picking;
    device->switcher_touch_id = id;
    device->switcher_touch_time = time;
    device->switcher_touch_epoch = server->switcher_epoch;
    device->switcher_touch_x = device->switcher_touch_last_x = x;
    device->switcher_touch_y = device->switcher_touch_last_y = y;
    return true;
}

static void switcher_touch_finish(struct device *device, uint32_t time) {
    struct server *server = device->server;
    device->switcher_touch_active = false;
    if (device->switcher_touch_invalid || !switcher_touch_allowed(server)
            || server->switcher_epoch != device->switcher_touch_epoch) return;
    double x = device->switcher_touch_last_x, y = device->switcher_touch_last_y;
    double dx = x - device->switcher_touch_x, dy = y - device->switcher_touch_y;
    const uint32_t elapsed = time - device->switcher_touch_time;
    if (!server->switcher_touch_output || server->switcher_device != device) return;
    if (fabs(dx) <= 24 && fabs(dy) >= 48) {
        /* Swipe to advance the highlight, scrolling the list when needed. */
        step_switcher_on_output(device, dy > 0, server->switcher_touch_output);
        return;
    }
    if (device->switcher_touch_moved || elapsed > 550) return;
    const struct wlr_box box = server->switcher_touch_box;
    const size_t row = switcher_touch_row(x - box.x, y - box.y, box.width, server->switcher_touch_rows);
    const size_t down_row = switcher_touch_row(device->switcher_touch_x - box.x,
        device->switcher_touch_y - box.y, box.width, server->switcher_touch_rows);
    if (row != down_row) return;
    if (row < server->switcher_touch_rows) {
        server->switcher_selected = server->switcher_touch_first + row;
        commit_switcher(server);
    } else {
        cancel_switcher(server);
    }
}

// KDE's touchscreen edges (touch_edges.c): any time, as in KWin, but never
// while locked, under the sleep veil, over an exclusive layer or while a window
// chooser is open.
static void touch_edges_reload(struct server *server) {
    char *kwinrc = read_config_text("kwinrc");
    struct touch_edges_config config;
    touch_edges_config_from_kwinrc(kwinrc, &config);
    free(kwinrc);
    for (int edge = 0; edge < TOUCH_EDGE_COUNT; edge++) {
        if (config.edges[edge].action == SCREEN_EDGE_ACTION_ACTIVITY_MANAGER) {
            config.edges[edge].action = SCREEN_EDGE_ACTION_NONE;   // Lavender has no activities
        }
    }
    touch_edges_init(&server->touch_edges, &config);
}

static bool touch_edge_begin(struct device *device, int32_t id, double lx, double ly) {
    struct server *server = device->server;
    struct wlr_output *output = wlr_output_layout_output_at(server->layout, lx, ly);
    const bool allowed = output && !server->locked && !server->sleep_veil && !exclusive_layer(server)
        && !server->switcher_device;
    struct touch_edges_display display = {0};
    if (allowed) {
        struct wlr_box box;
        wlr_output_layout_get_box(server->layout, output, &box);
        display = (struct touch_edges_display){box.x, box.y, box.width, box.height};
    }
    return touch_edges_down(&server->touch_edges, device, id, lx, ly, allowed ? &display : NULL);
}

static void run_touch_edge(struct device *device, const struct touch_edge_binding *fired) {
    struct server *server = device->server;
    if (server->locked) {
        return;
    }
    if (fired->window_switcher) {
        struct wlr_output *output = wlr_output_layout_output_at(server->layout,
            server->touch_edges.start_x, server->touch_edges.start_y);
        if (output) {
            step_switcher_on_output(device, false, output);
        }
    } else if (fired->action != SCREEN_EDGE_ACTION_NONE) {
        run_screen_edge_action(server, fired->action);
    }
}

// KWin's three-finger touchscreen swipes (touch_swipe.c): left and right switch
// the virtual desktop, the same way round as the touchpad swipe. When the third
// finger lands the compositor takes every finger and cancels the apps' touches.
static bool touch_swipe_begin(struct device *device, int32_t id, double lx, double ly) {
    struct server *server = device->server;
    if (server->locked || server->sleep_veil || server->touch_edges.tracking) {
        touch_swipe_cancel(&server->touch_swipe);
        return false;
    }
    const bool was_active = server->touch_swipe.active;
    if (!touch_swipe_down(&server->touch_swipe, device, id, lx, ly)) {
        return false;
    }
    if (!was_active) {
        cancel_touches(server);
        struct device *other;
        wl_list_for_each(other, &server->devices, link) {
            if (other->switcher_touch_active) {
                other->switcher_touch_active = false;
                if (server->switcher_device == other) cancel_switcher(server);
            }
        }
    }
    return true;
}

static void run_touch_swipe(struct server *server, enum touch_swipe_direction fired) {
    if (server->locked) {
        return;
    }
    if (fired == TOUCH_SWIPE_LEFT) {
        select_workspace(server, server->workspace + 1, false);
    } else if (fired == TOUCH_SWIPE_RIGHT && server->workspace > 0) {
        select_workspace(server, server->workspace - 1, false);
    }
}

static void touch_down(struct wl_listener *listener, void *data) {
    struct device *device = wl_container_of(listener, device, touch_down);
    const struct wlr_touch_down_event *event = data;
    struct server *server = device->server;
    server->super_tap_device = NULL;
    server->last_input_touch = true;
    note_input_activity(server);
    if (find_touch(device, event->touch_id)) {
        return;
    }
    double lx, ly;
    if (!touch_layout_coordinates(device, event->x, event->y, &lx, &ly)) {
        return;
    }
    if (prompt_up(server)) {
        prompt_press(server, lx, ly);
        return;
    }
    if (shot_pick_up(server)) {
        shot_pick_touch(server, lx, ly);
        return;
    }
    if (touch_swipe_begin(device, event->touch_id, lx, ly)) return;
    if (touch_edge_begin(device, event->touch_id, lx, ly)) {
        touch_swipe_cancel(&server->touch_swipe);
        return;
    }
    if (switcher_touch_begin(device, event->touch_id, event->time_msec, lx, ly)) return;
    struct wlr_surface *surface = NULL;
    struct wlr_scene_node *node = NULL;
    double sx, sy;
    struct focus_target *target = surface_target(server, lx, ly, &surface, &node, &sx, &sy);
    input_method_press(server, surface);   // tracker #1017, piece G
    int node_x, node_y;
    if (!surface || !node || !wlr_scene_node_coords(node, &node_x, &node_y)) {
        return;
    }
    struct wlr_seat_client *client = wlr_seat_client_for_wl_client(server->seat,
        wl_resource_get_client(surface->resource));
    if (!client || wl_list_empty(&client->touches)) {
        return;
    }
    struct touch_contact *contact = calloc(1, sizeof(*contact));
    if (!contact) {
        return;
    }
    int32_t seat_id;
    do {
        seat_id = server->next_touch_id++ & INT32_MAX;
    } while (wlr_seat_touch_get_point(server->seat, seat_id));
    if (!wlr_seat_touch_notify_down(server->seat, surface, event->time_msec, seat_id, sx, sy)) {
        free(contact);
        return;
    }
    contact->device = device;
    contact->device_id = event->touch_id;
    contact->seat_id = seat_id;
    contact->node = node;
    // Hit testing includes a scene-surface clip offset that raw node coordinates omit.
    contact->clip_x = sx - (lx - node_x);
    contact->clip_y = sy - (ly - node_y);
    wl_list_insert(&server->touch_contacts, &contact->link);
    listen_wayland(&node->events.destroy, &contact->node_destroy, touch_node_destroyed);
    listen_wayland(&surface->events.unmap, &contact->surface_unmap, touch_surface_unmapped);

    focus_input_target(server, target, surface);
}

static void touch_up(struct wl_listener *listener, void *data) {
    struct device *device = wl_container_of(listener, device, touch_up);
    const struct wlr_touch_up_event *event = data;
    note_input_activity(device->server);
    enum touch_swipe_direction swiped;
    if (touch_swipe_up(&device->server->touch_swipe, device, event->touch_id, &swiped)) {
        run_touch_swipe(device->server, swiped);
        return;
    }
    struct touch_edge_binding fired;
    if (touch_edges_up(&device->server->touch_edges, device, event->touch_id, &fired)) {
        run_touch_edge(device, &fired);
        return;
    }
    if (device->switcher_touch_active && device->switcher_touch_id == event->touch_id) {
        switcher_touch_finish(device, event->time_msec);
        return;
    }
    struct touch_contact *contact = find_touch(device, event->touch_id);
    if (contact) {
        int x, y;
        if (!wlr_scene_node_coords(contact->node, &x, &y)) {
            cancel_touch(contact);
        } else {
            if (wlr_seat_touch_get_point(device->server->seat, contact->seat_id)) {
                wlr_seat_touch_notify_up(device->server->seat, event->time_msec, contact->seat_id);
            }
            forget_touch(contact);
        }
    }
}

static void touch_motion(struct wl_listener *listener, void *data) {
    struct device *device = wl_container_of(listener, device, touch_motion);
    const struct wlr_touch_motion_event *event = data;
    note_input_activity(device->server);
    {
        // The swipe follows every finger, so the travel counts from the third finger on.
        double swipe_x, swipe_y;
        if (touch_layout_coordinates(device, event->x, event->y, &swipe_x, &swipe_y)
                && touch_swipe_motion(&device->server->touch_swipe, device, event->touch_id, swipe_x, swipe_y)) {
            return;
        }
    }
    if (device->server->touch_edges.tracking) {
        // Every finger belongs to the edge swipe while it runs.
        double edge_x, edge_y;
        if (touch_layout_coordinates(device, event->x, event->y, &edge_x, &edge_y)) {
            touch_edges_motion(&device->server->touch_edges, device, event->touch_id, edge_x, edge_y);
        }
        return;
    }
    if (device->switcher_touch_active && device->switcher_touch_id == event->touch_id) {
        if (!touch_layout_coordinates(device, event->x, event->y,
                &device->switcher_touch_last_x, &device->switcher_touch_last_y))
            device->switcher_touch_invalid = true;
        if (fabs(device->switcher_touch_last_x - device->switcher_touch_x) > 14
                || fabs(device->switcher_touch_last_y - device->switcher_touch_y) > 14)
            device->switcher_touch_moved = true;
        return;
    }
    struct touch_contact *contact = find_touch(device, event->touch_id);
    if (!contact) {
        return;
    }
    if (!wlr_seat_touch_get_point(device->server->seat, contact->seat_id)) {
        forget_touch(contact);
        return;
    }
    int node_x, node_y;
    double lx, ly;
    if (!wlr_scene_node_coords(contact->node, &node_x, &node_y)
            || !touch_layout_coordinates(device, event->x, event->y, &lx, &ly)) {
        cancel_touch(contact);
        return;
    }
    wlr_seat_touch_notify_motion(device->server->seat, event->time_msec, contact->seat_id,
        lx - node_x + contact->clip_x, ly - node_y + contact->clip_y);
}

static void cancel_device_touches(struct device *device) {
    struct touch_contact *contact;
    // Cancelling a client may also remove contacts from other devices, so rescan.
    for (;;) {
        struct touch_contact *owned = NULL;
        wl_list_for_each(contact, &device->server->touch_contacts, link) {
            if (contact->device == device) {
                owned = contact;
                break;
            }
        }
        if (!owned) {
            return;
        }
        cancel_touch(owned);
    }
}

static void touch_cancel(struct wl_listener *listener, void *data) {
    struct device *device = wl_container_of(listener, device, touch_cancel);
    const struct wlr_touch_cancel_event *event = data;
    if (device->server->touch_swipe.active) {
        touch_swipe_cancel(&device->server->touch_swipe);
        return;
    }
    if (device->server->touch_edges.tracking) {
        touch_edges_cancel(&device->server->touch_edges);
        return;
    }
    if (device->switcher_touch_active && device->switcher_touch_id == event->touch_id) {
        device->switcher_touch_active = false;
        if (device->server->switcher_device == device) cancel_switcher(device->server);
        return;
    }
    enum touch_swipe_direction ignored;
    touch_swipe_up(&device->server->touch_swipe, device, event->touch_id, &ignored);   // forget the finger
    struct touch_contact *contact = find_touch(device, event->touch_id);
    if (contact) {
        cancel_touch(contact);
    }
}

static void touch_frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct device *device = wl_container_of(listener, device, touch_frame);
    wlr_seat_touch_notify_frame(device->server->seat);
}

static void attach_touch_device(struct device *device) {
    struct wlr_touch *touch = wlr_touch_from_input_device(device->handle);
    wlr_cursor_attach_input_device(device->server->cursor, device->handle);
    listen_wayland(&touch->events.down, &device->touch_down, touch_down);
    listen_wayland(&touch->events.up, &device->touch_up, touch_up);
    listen_wayland(&touch->events.motion, &device->touch_motion, touch_motion);
    listen_wayland(&touch->events.cancel, &device->touch_cancel, touch_cancel);
    listen_wayland(&touch->events.frame, &device->touch_frame, touch_frame);
}

static void detach_touch_device(struct device *device) {
    cancel_device_touches(device);
    touch_swipe_cancel(&device->server->touch_swipe);   // it may hold this device's fingers
    wl_list_remove(&device->touch_down.link);
    wl_list_remove(&device->touch_up.link);
    wl_list_remove(&device->touch_motion.link);
    wl_list_remove(&device->touch_cancel.link);
    wl_list_remove(&device->touch_frame.link);
}

static int clamp_window_size(double size, int minimum, int maximum) {
    minimum = minimum > 0 ? minimum : 1;
    maximum = maximum > 0 ? maximum : INT_MAX;
    if (size <= minimum) {
        return minimum;
    }
    return size >= maximum ? maximum : (int)size;
}

static int layout_coordinate(double coordinate) {
    if (coordinate <= INT_MIN) {
        return INT_MIN;
    }
    return coordinate >= INT_MAX ? INT_MAX : (int)coordinate;
}

static void resize_window(struct server *server) {
    struct window *window = server->grabbed_window;
    const struct wlr_box origin = server->resize_origin;
    const struct window_size_limits limits = window->ops->get_limits(window);
    double dx = server->cursor->x - server->move_offset_x - origin.x;
    double dy = server->cursor->y - server->move_offset_y - origin.y;
    const uint32_t edges = server->resize_edges;
    int width = origin.width, height = origin.height;
    if (edges & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT)) {
        width = clamp_window_size(origin.width + (edges & WLR_EDGE_LEFT ? -dx : dx),
            limits.min_width, limits.max_width);
    }
    if (edges & (WLR_EDGE_TOP | WLR_EDGE_BOTTOM)) {
        height = clamp_window_size(origin.height + (edges & WLR_EDGE_TOP ? -dy : dy),
            limits.min_height, limits.max_height);
    }
    if (width == server->resize_width && height == server->resize_height) {
        return;
    }
    server->resize_width = width;
    server->resize_height = height;
    if (window->ops->request_resize_box) {
        struct wlr_box resize = {.x = origin.x, .y = origin.y, .width = width, .height = height};
        if (edges & WLR_EDGE_LEFT) {
            resize.x = layout_coordinate((double)origin.x + origin.width - width);
        }
        if (edges & WLR_EDGE_TOP) {
            resize.y = layout_coordinate((double)origin.y + origin.height - height);
        }
        window->ops->request_resize_box(window, &resize);
    } else {
        window->ops->request_size(window, width, height);
    }
}

static void constraint_pointer_focus_changed(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, constraint_pointer_focus);
    const struct wlr_seat_pointer_focus_change_event *event = data;
    if (server->pointer_constraint && event->new_surface != server->pointer_constraint->surface) {
        clear_pointer_constraint(server);
    }
}

static void constraint_keyboard_focus_changed(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, constraint_keyboard_focus);
    const struct wlr_seat_keyboard_focus_change_event *event = data;
    if (server->pointer_constraint && (!event->new_surface ||
            wlr_surface_get_root_surface(event->new_surface) !=
                wlr_surface_get_root_surface(server->pointer_constraint->surface))) {
        clear_pointer_constraint(server);
    }
}

static void pointer_constraint_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, pointer_constraint_destroy);
    server->pointer_constraint = NULL;
    wl_list_remove(&server->pointer_constraint_surface_commit.link);
    wl_list_remove(&listener->link);
}

static void pointer_constraint_surface_commit_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, pointer_constraint_surface_commit);
    struct wlr_surface *surface = NULL;
    double sx = 0, sy = 0;
    pointer_target(server, &surface, &sx, &sy);
    if (!surface || surface != server->pointer_constraint->surface ||
            !pixman_region32_contains_point(&server->pointer_constraint->region,
                layout_coordinate(sx), layout_coordinate(sy), NULL)) {
        clear_pointer_constraint(server);
    }
}

static void update_pointer_constraint(struct server *server, struct wlr_surface *surface,
        double sx, double sy) {
    if (!server->pointer_constraints) return;
    struct wlr_surface *keyboard = server->seat->keyboard_state.focused_surface;
    if (server->locked || server->grabbed_window || wlr_seat_pointer_has_grab(server->seat) ||
            !surface || !keyboard ||
            wlr_surface_get_root_surface(surface) != wlr_surface_get_root_surface(keyboard) ||
            surface != server->seat->pointer_state.focused_surface) {
        clear_pointer_constraint(server);
        return;
    }
    if (server->pointer_constraint && server->pointer_constraint->surface != surface) {
        clear_pointer_constraint(server);
    }
    struct wlr_pointer_constraint_v1 *constraint =
        wlr_pointer_constraints_v1_constraint_for_surface(server->pointer_constraints, surface, server->seat);
    if (constraint && !pixman_region32_contains_point(&constraint->region,
            layout_coordinate(sx), layout_coordinate(sy), NULL)) {
        clear_pointer_constraint(server);
        return;
    }
    if (constraint && !server->pointer_constraint) {
        server->pointer_constraint = constraint;
        listen_wayland(&constraint->events.destroy, &server->pointer_constraint_destroy,
            pointer_constraint_destroyed);
        listen_wayland(&surface->events.commit, &server->pointer_constraint_surface_commit,
            pointer_constraint_surface_commit_changed);
        wlr_pointer_constraint_v1_send_activated(constraint);
    }
}

static void new_pointer_constraint(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, new_pointer_constraint);
    struct wlr_surface *surface = NULL;
    double sx = 0, sy = 0;
    pointer_target(server, &surface, &sx, &sy);
    update_pointer_constraint(server, surface, sx, sy);
}

// The window menu (piece E of tracker #1017, window_menu.h): KWin's UserActionsMenu, drawn by the compositor on
// the switcher's layer, taking keys and clicks from the physical seat only while it is open.
static void window_menu_hide(struct server *server) {
    for (int i = 0; i < WINDOW_MENU_PANEL_COUNT; i++) {
        if (server->window_menu_surfaces[i]) {
            wlr_scene_node_destroy(&server->window_menu_surfaces[i]->node);
            server->window_menu_surfaces[i] = NULL;
        }
    }
    server->window_menu_open = false;
    server->window_menu_window = NULL;
}

static void window_menu_redraw(struct server *server) {
    for (int i = 0; i < WINDOW_MENU_PANEL_COUNT; i++) {
        if (server->window_menu_surfaces[i]) {
            wlr_scene_node_destroy(&server->window_menu_surfaces[i]->node);
            server->window_menu_surfaces[i] = NULL;
        }
    }
    if (!server->window_menu_open) return;
    const struct window_menu_panel *main_panel = &server->window_menu.panels[WINDOW_MENU_MAIN];
    struct wlr_output *at = wlr_output_layout_output_at(server->layout, main_panel->x, main_panel->y);
    const double scale = !at ? 1 : at->scale > 4 ? 4 : at->scale < 1 ? 1 : at->scale;
    for (int id = 0; id < WINDOW_MENU_PANEL_COUNT; id++) {
        struct wlr_buffer *pixels = window_menu_render(&server->window_menu, id, scale);
        if (!pixels) continue;
        struct wlr_scene_buffer *surface = wlr_scene_buffer_create(server->layers[WINDOW_SWITCHER], pixels);
        wlr_buffer_drop(pixels);
        if (!surface) continue;
        const struct window_menu_panel *panel = &server->window_menu.panels[id];
        wlr_scene_buffer_set_dest_size(surface, panel->width, panel->height);
        wlr_scene_node_set_position(&surface->node, panel->x, panel->y);
        server->window_menu_surfaces[id] = surface;
    }
}

static void show_window_menu(struct server *server, struct window *window, int x, int y) {
    if (server->locked || prompt_up(server) || !window->surface->mapped || !window_visible(window)) {
        return;
    }
    cancel_switcher(server);
    if (server->grabbed_window) finish_window_grab(server);
    struct window_menu_window_state state = {
        .desktop_count = (int)virtual_desktops_count(server->desktops),
        .on_desktops = window->desktops, .on_all_desktops = window_desktops_on_all(window->desktops),
        .can_add_desktop = virtual_desktops_count(server->desktops) < VIRTUAL_DESKTOPS_MAX,
        .maximizable = window->ops->set_maximized != NULL, .maximized = window->maximized,
        .minimizable = true, .closeable = !window->not_closeable,
        .movable = !window->fullscreen && !window->maximized, .resizable = !window->fullscreen && !window->maximized,
        .keep_above = window->keep_above, .keep_below = window->keep_below,
        .fullscreenable = window->ops->set_fullscreen != NULL, .fullscreen = window->fullscreen,
        .rules_supported = server->settings_app != NULL,
        .no_border_supported = window_server_side(window), .no_border = window->no_border,
    };
    for (int i = 0; i < state.desktop_count && i < WINDOW_MENU_MAX_DESKTOPS; i++) {
        const char *name = virtual_desktops_name(server->desktops, (unsigned)i);
        snprintf(state.desktop_names[i], sizeof(state.desktop_names[i]), "%s", name ? name : "");
    }
    const struct wlr_box box = window_layout_box(window);
    struct output *current = usable_window_output(server, box.x + box.width / 2.0, box.y + box.height / 2.0);
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (!output->handle->enabled || state.screen_count == WINDOW_MENU_MAX_SCREENS) continue;
        if (output == current) state.current_screen = state.screen_count;
        snprintf(state.screen_names[state.screen_count++], sizeof(state.screen_names[0]), "%s", output->handle->name);
    }
    window_menu_build(&server->window_menu, &state);
    struct output *place = output_for(server, wlr_output_layout_output_at(server->layout, x, y));
    if (!place) place = current;
    if (!place) return;
    struct wlr_box bounds;
    wlr_output_layout_get_box(server->layout, place->handle, &bounds);
    window_menu_place(&server->window_menu, x, y, bounds.x, bounds.y, bounds.width, bounds.height);
    server->window_menu_open = true;
    server->window_menu_window = window;
    wlr_seat_pointer_notify_clear_focus(server->seat);
    wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
    window_menu_redraw(server);
}

// The window a dialog belongs to, if it is mapped.
static struct window *window_parent(const struct window *window) {
    struct window *parent = NULL;
    if (window->handle && window->handle->parent) {
        struct wlr_scene_tree *contents = window->handle->parent->base->data;
        const struct focus_target *target = contents ? contents->node.parent->node.data : NULL;
        parent = target ? target->window : NULL;
    } else if (window->xsurface && window->xsurface->parent) {
        parent = window->xsurface->parent->data;
    }
    return parent && parent->tree && !wl_list_empty(&parent->mapped_link) ? parent : NULL;
}

// Workspace::sendWindowToDesktops and Window::setDesktops: the window and its dialogs go to `desktops`
// (empty: every desktop). A window that leaves the current desktop hides and hands focus on; one that arrives
// shows. A rule that forces the window's desktops wins over everything but the rules themselves.
static void set_window_desktops(struct window *window, window_desktop_set desktops, bool from_rules) {
    struct server *server = window->server;
    if (window->desktops_forced && !from_rules) return;
    desktops = window_desktops_clamp(desktops, virtual_desktops_count(server->desktops), server->workspace);
    if (desktops == window->desktops) return;
    struct window *focused = keyboard_focused_window(server);
    window->desktops = desktops;
    struct window *other;
    wl_list_for_each(other, &server->mapped_windows, mapped_link) {
        if (other != window && window_parent(other) == window && !other->desktops_forced) other->desktops = desktops;
    }
    wl_list_for_each(other, &server->mapped_windows, mapped_link) {
        wlr_scene_node_set_enabled(&other->tree->node, window_visible(other));
        update_window_suspension(other);
    }
    sync_taskbar_windows(server);
    update_idle_inhibition(server);
    if (focused && !window_visible(focused)) {
        set_window_activated(focused, false);
        restore_focus(server);
    }
}

// The window menu's Add to New Desktop: a desktop at the end, and the window joins it.
static void add_window_to_new_desktop(struct window *window) {
    struct server *server = window->server;
    if (window->desktops_forced) return;
    const int position = virtual_desktops_insert(server->desktops, virtual_desktops_count(server->desktops), NULL);
    if (position < 0) return;
    set_window_desktops(window, window_desktops_add(window->desktops, (unsigned)position), false);
}

static void send_window_to_screen(struct window *window, int index) {
    struct server *server = window->server;
    struct output *output, *target = NULL;
    int n = 0;
    wl_list_for_each(output, &server->outputs, link) {
        if (!output->handle->enabled) continue;
        if (n++ == index) {
            target = output;
            break;
        }
    }
    if (!target || target->usable.width <= 0 || target->usable.height <= 0) return;
    if (window->tile_mode && !window->fullscreen && !window->maximized) {
        keep_tile_on(window, target);
        return;
    }
    const struct wlr_box box = window_layout_box(window);
    struct output *current = usable_window_output(server, box.x + box.width / 2.0, box.y + box.height / 2.0);
    if (current == target) return;
    position_window(window,
        target->usable.x + display_relative_offset(box.x, current ? current->usable.x : box.x, target->usable.width,
            box.width),
        target->usable.y + display_relative_offset(box.y, current ? current->usable.y : box.y, target->usable.height,
            box.height));
    if (window->maximized || window->fullscreen) {
        window->configured_area = (struct wlr_box){0};
        window->fullscreen_moved = window->fullscreen;
        update_window_area(window);
    }
}

// Move and Resize from the menu: the window follows the pointer until the next click, as in KWin.
static void start_menu_grab(struct window *window, bool resize) {
    struct server *server = window->server;
    if (window->fullscreen || window->maximized || server->grabbed_window) return;
    const struct wlr_box box = window_layout_box(window);
    wlr_cursor_warp(server->cursor, NULL, resize ? box.x + box.width - 1 : box.x + box.width / 2.0,
        resize ? box.y + box.height - 1 : box.y + box.height / 2.0);
    if (!grab_window_now(window)) return;
    if (resize) start_window_resize(window, WLR_EDGE_BOTTOM | WLR_EDGE_RIGHT);
    server->menu_grab = true;
}

static void run_window_menu_command(struct server *server, struct window *window, enum window_menu_command command,
        int argument) {
    if (!window || !window->surface->mapped || server->locked) return;
    switch (command) {
    case WINDOW_MENU_MOVE_TO_DESKTOP:
        if (argument >= 0) set_window_desktops(window, window_desktops_only((unsigned)argument), false);
        break;
    case WINDOW_MENU_TOGGLE_DESKTOP:
        if (argument >= 0) set_window_desktops(window, window_desktops_toggle(window->desktops, (unsigned)argument), false);
        break;
    case WINDOW_MENU_ALL_DESKTOPS:
        set_window_desktops(window, window_desktops_set_on_all(window->desktops,
            !window_desktops_on_all(window->desktops), server->workspace), false);
        break;
    case WINDOW_MENU_ADD_TO_NEW_DESKTOP:
        add_window_to_new_desktop(window);
        break;
    case WINDOW_MENU_MOVE_TO_SCREEN:
        send_window_to_screen(window, argument);
        break;
    case WINDOW_MENU_MAXIMIZE:
        maximize_window(window, !window->maximized);
        break;
    case WINDOW_MENU_MINIMIZE:
        minimize_window(window);
        break;
    case WINDOW_MENU_KEEP_ABOVE:
        set_window_keep_above(window, !window->keep_above);
        break;
    case WINDOW_MENU_KEEP_BELOW:
        set_window_keep_below(window, !window->keep_below);
        break;
    case WINDOW_MENU_FULLSCREEN:
        fullscreen_window(window, !window->fullscreen);
        break;
    case WINDOW_MENU_MOVE:
    case WINDOW_MENU_RESIZE:
        start_menu_grab(window, command == WINDOW_MENU_RESIZE);
        break;
    case WINDOW_MENU_WINDOW_RULES:
    case WINDOW_MENU_APPLICATION_RULES:
        // RuleBook::edit opens the rules page for this window; filling it in needs getWindowInfo, still to come.
        open_settings_page(server, "kcm_kwinrules");
        break;
    case WINDOW_MENU_CLOSE:
        if (!window->not_closeable) window->ops->request_close(window);
        break;
    case WINDOW_MENU_NO_BORDER:
        set_window_no_border(window, !window->no_border);
        break;
    default:
        break;
    }
}

static void finish_window_menu(struct server *server, struct window_menu_result result) {
    if (result.close) {
        struct window *window = server->window_menu_window;
        window_menu_hide(server);
        if (result.command != WINDOW_MENU_NONE) run_window_menu_command(server, window, result.command, result.argument);
    } else if (result.redraw) {
        window_menu_redraw(server);
    }
}

// The tile editor (piece E6 of tracker #1017, tile_editor.h): KWin's tileseditor effect, drawn by the compositor
// over every display on the switcher's layer, taking the physical seat's pointer and keys while it is open.
static struct tile_editor_display *tile_editor_display_at(struct server *server, double x, double y) {
    struct wlr_output *at = wlr_output_layout_output_at(server->layout, x, y);
    for (size_t i = 0; i < server->tile_editor_display_count; i++) {
        if (server->tile_editor_displays[i].output->handle == at) return &server->tile_editor_displays[i];
    }
    return NULL;
}

static bool tile_editor_view_of(struct server *server, struct tile_editor_display *display,
        struct tile_editor_view *view, struct wlr_box *bounds) {
    wlr_output_layout_get_box(server->layout, display->output->handle, bounds);
    if (bounds->width <= 0 || bounds->height <= 0) return false;
    const struct wlr_box usable = display->output->usable;
    *view = (struct tile_editor_view){
        .width = bounds->width, .height = bounds->height,
        .area = {usable.x - bounds->x, usable.y - bounds->y, usable.width, usable.height},
        .layouts_open = display->layouts_open, .hover = display->hover,
    };
    return usable.width > 0 && usable.height > 0;
}

static void tile_editor_redraw(struct server *server) {
    for (size_t i = 0; i < server->tile_editor_display_count; i++) {
        struct tile_editor_display *display = &server->tile_editor_displays[i];
        struct tile_editor_view view;
        struct wlr_box bounds;
        struct tile_layout *layout = tile_layout_for(server, server->workspace, display->output);
        if (!layout || !tile_editor_view_of(server, display, &view, &bounds)) continue;
        const double scale = display->output->handle->scale;
        struct wlr_buffer *pixels = tile_editor_render(&layout->tiles, &view, scale > 4 ? 4 : scale < 1 ? 1 : scale);
        if (!pixels) continue;
        if (!display->surface) {
            display->surface = wlr_scene_buffer_create(server->layers[WINDOW_SWITCHER], pixels);
        } else {
            wlr_scene_buffer_set_buffer(display->surface, pixels);
        }
        wlr_buffer_drop(pixels);
        if (!display->surface) continue;
        wlr_scene_buffer_set_dest_size(display->surface, bounds.width, bounds.height);
        wlr_scene_node_set_position(&display->surface->node, bounds.x, bounds.y);
    }
}

static void close_tile_editor(struct server *server) {
    if (!server->tile_editor_open) return;
    for (size_t i = 0; i < server->tile_editor_display_count; i++) {
        if (server->tile_editor_displays[i].surface) {
            wlr_scene_node_destroy(&server->tile_editor_displays[i].surface->node);
        }
    }
    server->tile_editor_display_count = 0;
    server->tile_editor_open = false;
    server->tile_editor_drag = (struct tile_editor_hit){.action = TILE_EDITOR_NONE, .tile = -1};
    // A layout changed in the editor is saved now rather than in two seconds.
    if (server->tile_save_timer) save_tile_layouts(server);
}

static void open_tile_editor(struct server *server) {
    if (server->tile_editor_open || server->locked || prompt_up(server) || server->grabbed_window
            || server->window_menu_open || server->picking_window) {
        return;
    }
    cancel_switcher(server);
    overview_close(server->overview);
    server->tile_editor_display_count = 0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (!output->handle->enabled || output->usable.width <= 0 || output->usable.height <= 0) continue;
        if (server->tile_editor_display_count == sizeof(server->tile_editor_displays) / sizeof(server->tile_editor_displays[0])) {
            break;
        }
        server->tile_editor_displays[server->tile_editor_display_count++] = (struct tile_editor_display){
            .output = output, .hover = {.action = TILE_EDITOR_NONE, .tile = -1},
        };
    }
    if (server->tile_editor_display_count == 0) return;
    server->tile_editor_open = true;
    server->tile_editor_drag = (struct tile_editor_hit){.action = TILE_EDITOR_NONE, .tile = -1};
    wlr_seat_pointer_notify_clear_focus(server->seat);
    wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
    tile_editor_redraw(server);
}

// What a press on the editor does.
static void tile_editor_press(struct server *server, struct tile_editor_display *display, struct tile_editor_hit hit) {
    struct tile_layout *layout = tile_layout_for(server, server->workspace, display->output);
    if (!layout) return;
    struct custom_tiles *tiles = &layout->tiles;
    bool changed = false;
    switch (hit.action) {
    case TILE_EDITOR_BACKGROUND:
        close_tile_editor(server);
        return;
    case TILE_EDITOR_SPLIT_HORIZONTAL:
        changed = custom_tiles_split(tiles, hit.tile, CUSTOM_TILE_HORIZONTAL) >= 0;
        break;
    case TILE_EDITOR_SPLIT_VERTICAL:
        changed = custom_tiles_split(tiles, hit.tile, CUSTOM_TILE_VERTICAL) >= 0;
        break;
    case TILE_EDITOR_ADD_FLOATING:
        changed = custom_tiles_split(tiles, hit.tile, CUSTOM_TILE_FLOATING) >= 0;
        break;
    case TILE_EDITOR_DELETE:
        changed = custom_tiles_remove(tiles, hit.tile);
        break;
    case TILE_EDITOR_PADDING_LESS:
    case TILE_EDITOR_PADDING_MORE: {
        const double padding = tiles->padding + (hit.action == TILE_EDITOR_PADDING_MORE ? 1 : -1);
        if (padding >= 0 && padding <= TILE_EDITOR_PADDING_MAX) {
            tiles->padding = padding;
            changed = true;
        }
        break;
    }
    case TILE_EDITOR_LOAD_LAYOUT:
        display->layouts_open = true;
        break;
    case TILE_EDITOR_CLOSE_LAYOUTS:
        display->layouts_open = false;
        break;
    case TILE_EDITOR_PRESET_TWO_COLUMNS:
    case TILE_EDITOR_PRESET_THREE_COLUMNS:
    case TILE_EDITOR_PRESET_TWO_COLUMNS_SPLIT:
        changed = tile_editor_apply_preset(tiles, hit.action);
        display->layouts_open = false;
        break;
    case TILE_EDITOR_EDGE:
    case TILE_EDITOR_MOVE:
        server->tile_editor_drag = hit;
        server->tile_editor_drag_output = display->output;
        server->tile_editor_drag_x = server->cursor->x;
        server->tile_editor_drag_y = server->cursor->y;
        break;
    case TILE_EDITOR_PANEL:
    case TILE_EDITOR_NONE:
        break;
    }
    if (changed) {
        tile_layout_changed(server, layout);
        relayout_custom_tiles(server);
    }
    tile_editor_redraw(server);
}

// A handle drag moves the tile's edge to the pointer (ResizeHandle.qml, Tile::resizeByPixels); a floating tile
// follows the pointer inside its layout (CustomTile::moveByPixels).
static void tile_editor_drag_to(struct server *server) {
    struct output *output = server->tile_editor_drag_output;
    struct tile_layout *layout = output ? tile_layout_for(server, server->workspace, output) : NULL;
    if (!layout || !custom_tiles_valid(&layout->tiles, server->tile_editor_drag.tile)) return;
    struct custom_tiles *tiles = &layout->tiles;
    const struct wlr_box area = output->usable;
    const int tile = server->tile_editor_drag.tile;
    bool changed;
    if (server->tile_editor_drag.action == TILE_EDITOR_EDGE) {
        const enum custom_tile_edge edge = server->tile_editor_drag.edge;
        const double position = edge == CUSTOM_TILE_LEFT || edge == CUSTOM_TILE_RIGHT
            ? (server->cursor->x - area.x) / area.width : (server->cursor->y - area.y) / area.height;
        changed = custom_tiles_move_edge(tiles, tile, edge, position);
    } else {
        struct custom_tile_rect r = tiles->tiles[tile].rect;
        const struct custom_tile_rect bounds = tiles->tiles[tiles->tiles[tile].parent].rect;
        double dx = (server->cursor->x - server->tile_editor_drag_x) / area.width;
        double dy = (server->cursor->y - server->tile_editor_drag_y) / area.height;
        dx = fmax(dx, bounds.x - r.x);
        dx = fmin(dx, bounds.x + bounds.width - (r.x + r.width));
        dy = fmax(dy, bounds.y - r.y);
        dy = fmin(dy, bounds.y + bounds.height - (r.y + r.height));
        r.x += dx;
        r.y += dy;
        changed = custom_tiles_set_rect(tiles, tile, r);
    }
    server->tile_editor_drag_x = server->cursor->x;
    server->tile_editor_drag_y = server->cursor->y;
    if (changed) {
        tile_layout_changed(server, layout);
        relayout_custom_tiles(server);
        tile_editor_redraw(server);
    }
}

static bool tile_editor_pointer_moved(struct server *server) {
    if (!server->tile_editor_open) return false;
    if (server->locked) {
        close_tile_editor(server);
        return false;
    }
    wlr_seat_pointer_notify_clear_focus(server->seat);
    if (server->tile_editor_drag.action != TILE_EDITOR_NONE) {
        tile_editor_drag_to(server);
        return true;
    }
    struct tile_editor_display *display = tile_editor_display_at(server, server->cursor->x, server->cursor->y);
    bool redraw = false;
    for (size_t i = 0; i < server->tile_editor_display_count; i++) {
        struct tile_editor_display *other = &server->tile_editor_displays[i];
        struct tile_editor_hit hover = {.action = TILE_EDITOR_NONE, .tile = -1};
        struct tile_editor_view view;
        struct wlr_box bounds;
        struct tile_layout *layout = tile_layout_for(server, server->workspace, other->output);
        if (other == display && layout && tile_editor_view_of(server, other, &view, &bounds)) {
            hover = tile_editor_hit_test(&layout->tiles, &view, server->cursor->x - bounds.x,
                server->cursor->y - bounds.y);
        }
        if (!tile_editor_hit_same(hover, other->hover)) {
            other->hover = hover;
            redraw = true;
        }
    }
    const char *cursor = "default";
    if (display && display->hover.action == TILE_EDITOR_EDGE) {
        cursor = display->hover.edge == CUSTOM_TILE_LEFT || display->hover.edge == CUSTOM_TILE_RIGHT
            ? "ew-resize" : "ns-resize";
    } else if (display && display->hover.action == TILE_EDITOR_MOVE) {
        cursor = "move";
    }
    wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, cursor);
    if (redraw) tile_editor_redraw(server);
    return true;
}

static bool tile_editor_button_event(struct server *server, const struct wlr_pointer_button_event *event) {
    if (server->tile_editor_button && event->state == WL_POINTER_BUTTON_STATE_RELEASED
            && event->button == server->tile_editor_button) {
        server->tile_editor_button = 0;
        server->tile_editor_drag = (struct tile_editor_hit){.action = TILE_EDITOR_NONE, .tile = -1};
        return true;
    }
    if (!server->tile_editor_open) return false;
    if (event->state != WL_POINTER_BUTTON_STATE_PRESSED) return true;
    server->tile_editor_button = event->button;
    if (event->button != BTN_LEFT) return true;
    struct tile_editor_display *display = tile_editor_display_at(server, server->cursor->x, server->cursor->y);
    struct tile_layout *layout = display ? tile_layout_for(server, server->workspace, display->output) : NULL;
    struct tile_editor_view view;
    struct wlr_box bounds;
    if (!layout || !tile_editor_view_of(server, display, &view, &bounds)) return true;
    tile_editor_press(server, display,
        tile_editor_hit_test(&layout->tiles, &view, server->cursor->x - bounds.x, server->cursor->y - bounds.y));
    return true;
}

// Meta+T (KWin's "Edit Tiles") opens and closes the editor; while it is open, Escape closes the Load Layout
// dialog or the editor, Alt+L opens the dialog, and every other key stays with the editor.
static bool tile_editor_handle_key(struct server *server, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    if (server->tile_editor_key && event->keycode == server->tile_editor_key
            && event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        server->tile_editor_key = 0;
        return true;
    }
    const uint32_t modifiers = wlr_keyboard_get_modifiers(keyboard)
        & (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT | WLR_MODIFIER_ALT | WLR_MODIFIER_CTRL);
    const bool pressed = event->state == WL_KEYBOARD_KEY_STATE_PRESSED;
    const xkb_keysym_t sym = xkb_state_key_get_one_sym(keyboard->xkb_state, event->keycode + 8);
    const bool toggle = pressed && modifiers == WLR_MODIFIER_LOGO && (sym == XKB_KEY_t || sym == XKB_KEY_T);
    if (!server->tile_editor_open) {
        if (!toggle || server->locked || server->focused_layer) return false;
        open_tile_editor(server);
        if (!server->tile_editor_open) return false;
        server->tile_editor_key = event->keycode;
        return true;
    }
    if (server->locked) {
        close_tile_editor(server);
        return false;
    }
    if (!pressed) return true;
    server->tile_editor_key = event->keycode;
    if (toggle) {
        close_tile_editor(server);
    } else if (sym == XKB_KEY_Escape) {
        struct tile_editor_display *display = tile_editor_display_at(server, server->cursor->x, server->cursor->y);
        if (display && display->layouts_open) {
            display->layouts_open = false;
            tile_editor_redraw(server);
        } else {
            close_tile_editor(server);
        }
    } else if (modifiers == WLR_MODIFIER_ALT && (sym == XKB_KEY_l || sym == XKB_KEY_L)) {
        struct tile_editor_display *display = tile_editor_display_at(server, server->cursor->x, server->cursor->y);
        if (display) {
            display->layouts_open = true;
            tile_editor_redraw(server);
        }
    }
    return true;
}

static bool window_menu_pointer_moved(struct server *server) {
    if (server->picking_window) {
        // Picking a window for the Window Rules page: no client sees the pointer until the click.
        wlr_seat_pointer_notify_clear_focus(server->seat);
        wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "crosshair");
        return true;
    }
    if (!server->window_menu_open) return false;
    if (server->locked) {
        window_menu_hide(server);
        return false;
    }
    finish_window_menu(server, window_menu_pointer_motion(&server->window_menu, server->cursor->x, server->cursor->y));
    return true;
}

static bool window_menu_button(struct server *server, const struct wlr_pointer_button_event *event) {
    if (server->window_menu_button && event->state == WL_POINTER_BUTTON_STATE_RELEASED
            && event->button == server->window_menu_button) {
        server->window_menu_button = 0;
        return true;
    }
    if (!server->window_menu_open) return false;
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED) {
        server->window_menu_button = event->button;
        finish_window_menu(server, window_menu_pointer_press(&server->window_menu, server->cursor->x,
            server->cursor->y));
    }
    return true;
}

// Alt+F3 opens the menu for the focused window (KWin's "Window Operations Menu"); while it is open every key
// goes to it.
static bool window_menu_handle_key(struct server *server, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    if (server->window_menu_key && event->keycode == server->window_menu_key
            && event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        server->window_menu_key = 0;
        return true;
    }
    const uint32_t modifiers = wlr_keyboard_get_modifiers(keyboard)
        & (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT | WLR_MODIFIER_ALT | WLR_MODIFIER_CTRL);
    if (server->picking_window && event->state == WL_KEYBOARD_KEY_STATE_PRESSED && event->keycode == KEY_ESC) {
        finish_window_pick(server, false);
        server->window_menu_key = event->keycode;
        return true;
    }
    if (!server->window_menu_open) {
        if (event->state != WL_KEYBOARD_KEY_STATE_PRESSED || event->keycode != KEY_F3 || modifiers != WLR_MODIFIER_ALT
                || server->locked || server->focused_layer) {
            return false;
        }
        struct window *window = keyboard_focused_window(server);
        if (!window) return false;
        const struct wlr_box box = window_layout_box(window);
        show_window_menu(server, window, box.x, box.y);
        server->window_menu_key = event->keycode;
        return server->window_menu_open;
    }
    if (server->locked) {
        window_menu_hide(server);
        return false;
    }
    if (event->state != WL_KEYBOARD_KEY_STATE_PRESSED) return true;
    const xkb_keysym_t sym = xkb_state_key_get_one_sym(keyboard->xkb_state, event->keycode + 8);
    enum window_menu_key key;
    switch (sym) {
    case XKB_KEY_Up: key = WINDOW_MENU_KEY_UP; break;
    case XKB_KEY_Down: key = WINDOW_MENU_KEY_DOWN; break;
    case XKB_KEY_Left: key = WINDOW_MENU_KEY_LEFT; break;
    case XKB_KEY_Right: key = WINDOW_MENU_KEY_RIGHT; break;
    case XKB_KEY_Home: key = WINDOW_MENU_KEY_HOME; break;
    case XKB_KEY_End: key = WINDOW_MENU_KEY_END; break;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
    case XKB_KEY_space: key = WINDOW_MENU_KEY_ACTIVATE; break;
    case XKB_KEY_Escape: key = WINDOW_MENU_KEY_ESCAPE; break;
    default: {
        const uint32_t codepoint = xkb_keysym_to_utf32(sym);
        if (codepoint > 0x20 && codepoint < 0x7f) {
            finish_window_menu(server, window_menu_mnemonic(&server->window_menu, (char)codepoint));
        }
        return true;
    }
    }
    finish_window_menu(server, window_menu_key(&server->window_menu, key));
    return true;
}

// Runs what a screen edge or hot corner is set to do (Edge::handleAction). Effects' corners (Overview, Grid
// View, Present Windows) open piece C's overview.
static void facade_set_showing_desktop(void *data, bool showing);

static void run_screen_edge_action(struct server *server, enum screen_edge_action action) {
    switch (action) {
    case SCREEN_EDGE_ACTION_SHOW_DESKTOP:
        facade_set_showing_desktop(server, !server->showing_desktop);
        break;
    case SCREEN_EDGE_ACTION_LOCK_SCREEN:
        if (server->locker && !server->locked) start_child(server, server->locker, LOCKER_CHILD);
        break;
    case SCREEN_EDGE_ACTION_KRUNNER:
        if (server->runner && !server->locked) start_child(server, server->runner, APP_CHILD);
        break;
    case SCREEN_EDGE_ACTION_APPLICATION_LAUNCHER:
        if (server->launcher && !server->locked) start_child(server, server->launcher, LAUNCHER_CHILD);
        break;
    case SCREEN_EDGE_ACTION_OVERVIEW: toggle_overview(server, OVERVIEW_OVERVIEW); break;
    case SCREEN_EDGE_ACTION_OVERVIEW_GRID: toggle_overview(server, OVERVIEW_GRID); break;
    case SCREEN_EDGE_ACTION_WINDOW_VIEW: toggle_overview(server, OVERVIEW_PRESENT); break;
    case SCREEN_EDGE_ACTION_WINDOW_VIEW_ALL: toggle_overview(server, OVERVIEW_PRESENT_ALL); break;
    case SCREEN_EDGE_ACTION_WINDOW_VIEW_CLASS: toggle_overview(server, OVERVIEW_PRESENT_CLASS); break;
    default:
        break;
    }
}

static void check_screen_edges(struct server *server, uint32_t time) {
    if (server->locked || server->screen_edges.zone_count == 0) {
        return;
    }
    const struct window *focused = keyboard_focused_window(server);
    const struct screen_edges_input input = {
        .x = server->cursor->x, .y = server->cursor->y,
        .now_ms = activity_clock_ms(),
        .button_pressed = server->seat->pointer_state.button_count > 0 || server->policy_button,
        .moving_window = server->grabbed_window != NULL,
        .fullscreen = focused && focused->fullscreen,
    };
    (void)time;
    const struct screen_edges_result result = screen_edges_motion(&server->screen_edges, &input);
    if (result.push_back) {
        wlr_cursor_warp(server->cursor, NULL, result.push_x + 0.5, result.push_y + 0.5);
    }
    if (result.action != SCREEN_EDGE_ACTION_NONE) {
        wlr_log(WLR_DEBUG, "Screen edge %s fired", screen_edge_name(result.edge));
        run_screen_edge_action(server, result.action);
    }
}

static void focus_follows_pointer(struct server *server, struct focus_target *target);
static bool surface_layout_origin(struct server *server, const struct wlr_surface *surface, double *x, double *y);

static void pointer_motion(struct server *server, uint32_t time) {
    launch_session_pointer_moved(server->launch);
    if (server->drag_icon) {
        wlr_scene_node_set_position(&server->drag_icon->node,
            layout_coordinate(server->cursor->x), layout_coordinate(server->cursor->y));
    }
    if (prompt_up(server)) {
        // No client sees the pointer while the prompt is up.
        wlr_seat_pointer_notify_clear_focus(server->seat);
        return;
    }
    if (shot_pick_up(server)) {
        shot_pick_pointer(server);
        return;
    }
    if (window_menu_pointer_moved(server)) {
        return;
    }
    if (tile_editor_pointer_moved(server)) {
        return;
    }
    check_screen_edges(server, time);
    if (overview_current_mode(server->overview) != OVERVIEW_CLOSED) {
        overview_pointer_motion(server->overview, server->cursor->x, server->cursor->y);
        return;
    }
    if (server->grabbed_window) {
        if (server->resize_edges) {
            resize_window(server);
            return;
        }
        position_window(server->grabbed_window,
            layout_coordinate(server->cursor->x - server->move_offset_x),
            layout_coordinate(server->cursor->y - server->move_offset_y));
        update_snap_preview(server);
        return;
    }
    // Wayland's implicit pointer grab keeps the surface that received the
    // first button press until all buttons are released. wlroots' default
    // grab does not enforce this: notify_enter on a different surface also
    // resets its held buttons. Do not let hit-testing or decorations turn a
    // drag into a leave/tap. An xdg_popup grab only limits which clients get
    // the pointer, so the implicit grab still applies under it (a slider in
    // a grabbed popup). Data-device DND keeps its own focus policy.
    struct wlr_seat_pointer_state *pointer = &server->seat->pointer_state;
    const bool explicit_grab = wlr_seat_pointer_has_grab(server->seat) && server->seat->drag;
    if (pointer->button_count > 0 && pointer->focused_surface && !explicit_grab) {
        double origin_x, origin_y;
        if (surface_layout_origin(server, pointer->focused_surface, &origin_x, &origin_y)) {
            const double sx = server->cursor->x - origin_x;
            const double sy = server->cursor->y - origin_y;
            update_pointer_constraint(server, pointer->focused_surface, sx, sy);
            if (!server->pointer_constraint ||
                    server->pointer_constraint->type != WLR_POINTER_CONSTRAINT_V1_LOCKED) {
                wlr_seat_pointer_notify_motion(server->seat, time, sx, sy);
            }
        }
        return;
    }
    if (pointer_on_decoration(server, time)) {
        return;
    }
    struct wlr_surface *surface = NULL;
    double sx, sy;
    struct focus_target *target = pointer_target(server, &surface, &sx, &sy);
    focus_follows_pointer(server, surface ? target : NULL);
    if (!surface) {
        wlr_seat_pointer_notify_clear_focus(server->seat);
        clear_pointer_constraint(server);
        wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
        return;
    }
    wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
    update_pointer_constraint(server, surface, sx, sy);
    if (!server->pointer_constraint ||
            server->pointer_constraint->type != WLR_POINTER_CONSTRAINT_V1_LOCKED) {
        wlr_seat_pointer_notify_motion(server->seat, time, sx, sy);
    }
}

static void cursor_motion(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, motion);
    note_input_activity(server);
    struct wlr_pointer_motion_event *event = data;
    struct wlr_surface *surface = NULL;
    double sx = 0, sy = 0;
    const bool constrained = server->pointer_constraints &&
        !wl_list_empty(&server->pointer_constraints->constraints);
    if (constrained || (server->relative_pointer &&
            !wl_list_empty(&server->relative_pointer->relative_pointers))) {
        pointer_target(server, &surface, &sx, &sy);
        update_pointer_constraint(server, surface, sx, sy);
    }
    if (server->relative_pointer && !server->locked && !server->grabbed_window &&
            !wlr_seat_pointer_has_grab(server->seat)) {
        // A window or output can move between input events while seat focus is unchanged.
        if (surface && surface == server->seat->pointer_state.focused_surface) {
            wlr_relative_pointer_manager_v1_send_relative_motion(server->relative_pointer,
                server->seat, (uint64_t)event->time_msec * 1000, event->delta_x, event->delta_y,
                event->unaccel_dx, event->unaccel_dy);
        }
    }
    double dx = event->delta_x, dy = event->delta_y;
    if (server->pointer_constraint) {
        if (server->pointer_constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED) return;
        double x, y;
        if (!wlr_region_confine(&server->pointer_constraint->region, sx, sy, sx + dx, sy + dy, &x, &y)) return;
        dx = x - sx;
        dy = y - sy;
    }
    wlr_cursor_move(server->cursor, &event->pointer->base, dx, dy);
    pointer_motion(server, event->time_msec);
}

static void cursor_absolute_motion(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, absolute_motion);
    note_input_activity(server);
    struct wlr_pointer_motion_absolute_event *event = data;
    if (server->pointer_constraint) {
        struct wlr_surface *surface = NULL;
        double sx = 0, sy = 0;
        pointer_target(server, &surface, &sx, &sy);
        update_pointer_constraint(server, surface, sx, sy);
        if (server->pointer_constraint) {
            if (server->pointer_constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED) return;
            double lx, ly, x, y;
            wlr_cursor_absolute_to_layout_coords(server->cursor, &event->pointer->base, event->x, event->y, &lx, &ly);
            if (wlr_region_confine(&server->pointer_constraint->region, sx, sy,
                    sx + lx - server->cursor->x, sy + ly - server->cursor->y, &x, &y)) {
                wlr_cursor_move(server->cursor, &event->pointer->base, x - sx, y - sy);
                pointer_motion(server, event->time_msec);
            }
            return;
        }
    }
    wlr_cursor_warp_absolute(server->cursor, &event->pointer->base, event->x, event->y);
    pointer_motion(server, event->time_msec);
}

// Dropping a window on a screen edge, as KWin does (Window::checkQuickTilingMaximizationZones through
// tiling_drag_zone): near the left or right of the work area gives that half, near a corner the quarter, the
// top edge maximizes. Where the edge borders another display KWin waits 250 ms first, so a window can still be
// dragged across. While the window is dragged, a translucent rectangle shows where it would go.
static bool other_output_at(struct server *server, const struct output *self, double x, double y) {
    struct wlr_output *at = wlr_output_layout_output_at(server->layout, x, y);
    return at && at != self->handle;
}

static struct tiling_drag_zone snap_zone_at_pointer(struct server *server, struct output **output_out) {
    const struct tiling_drag_zone none = {0};
    struct window *window = server->grabbed_window;
    if (!window || server->resize_edges || window->fullscreen || window->maximized || !window->surface->mapped
            || !window_on_current_desktop(window)) {
        return none;
    }
    const double x = server->cursor->x, y = server->cursor->y;
    struct output *output = output_for(server, wlr_output_layout_output_at(server->layout, x, y));
    if (!output || !output->handle->enabled || output->usable.width <= 0 || output->usable.height <= 0) {
        return none;
    }
    struct wlr_box bounds;
    wlr_output_layout_get_box(server->layout, output->handle, &bounds);
    const struct wlr_box area = output->usable;
    const struct tiling_drag_input input = {
        .display = {bounds.x, bounds.y, bounds.width, bounds.height},
        .area = {area.x, area.y, area.width, area.height},
        .x = x, .y = y,
        .maximizable = window->ops->set_maximized != NULL,
        .display_left = other_output_at(server, output, area.x - 1, y),
        .display_right = other_output_at(server, output, area.x + area.width, y),
        .display_above = other_output_at(server, output, x, area.y - 1),
    };
    *output_out = output;
    return tiling_drag_zone(&server->tiling, &input);
}

static int snap_delay_elapsed(void *data) {
    struct server *server = data;
    if (server->grabbed_window) {
        update_snap_preview(server);
    }
    return 0;
}

// The zone under the pointer once KWin's wait at an inner edge has passed; TILE_NONE and no maximize until then.
static struct tiling_drag_zone settled_snap_zone(struct server *server, struct output **output_out) {
    const struct tiling_drag_zone zone = snap_zone_at_pointer(server, output_out);
    const uint64_t now = activity_clock_ms();
    if (zone.mode != server->snap_zone.mode || zone.maximize != server->snap_zone.maximize) {
        server->snap_zone = zone;
        server->snap_zone_since_ms = now;
        if (zone.inner_border && (zone.mode || zone.maximize)) {
            if (!server->snap_delay_timer) {
                server->snap_delay_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
                    snap_delay_elapsed, server);
            }
            if (server->snap_delay_timer) {
                wl_event_source_timer_update(server->snap_delay_timer, TILING_INNER_BORDER_DELAY_MS + 1);
            }
        }
    }
    if (zone.inner_border && now - server->snap_zone_since_ms < TILING_INNER_BORDER_DELAY_MS) {
        return (struct tiling_drag_zone){0};
    }
    return zone;
}

static void hide_snap_preview(struct server *server) {
    if (server->snap_preview) {
        wlr_scene_node_set_enabled(&server->snap_preview->node, false);
    }
}

static bool shift_held(struct server *server) {
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
    return keyboard && (wlr_keyboard_get_modifiers(keyboard) & WLR_MODIFIER_SHIFT);
}

static void show_snap_preview(struct server *server, struct wlr_box box) {
    if (!server->snap_preview) {
        const float color[4] = {0.07f, 0.17f, 0.31f, 0.35f};   // premultiplied blue
        server->snap_preview = wlr_scene_rect_create(server->layers[OVERLAY], 0, 0, color);
        if (!server->snap_preview) return;
    }
    wlr_scene_node_set_position(&server->snap_preview->node, box.x, box.y);
    wlr_scene_rect_set_size(server->snap_preview, box.width, box.height);
    wlr_scene_node_set_enabled(&server->snap_preview->node, true);
}

// Shift while moving a window (Window::handleInteractiveMoveResize): the outline shows the custom tile under the
// pointer, and quick tiling's zones are off. True while Shift is held.
static bool update_custom_snap(struct server *server) {
    server->custom_snap_tile = -1;
    server->custom_snap_output = NULL;
    struct window *window = server->grabbed_window;
    if (!window || server->resize_edges || window->fullscreen || !shift_held(server)) return false;
    server->snap_zone = (struct tiling_drag_zone){0};
    const double x = server->cursor->x, y = server->cursor->y;
    struct output *output = output_for(server, wlr_output_layout_output_at(server->layout, x, y));
    struct tile_layout *layout = output && output->usable.width > 0
        ? tile_layout_for(server, server->workspace, output) : NULL;
    const int tile = layout ? custom_tiles_pick(&layout->tiles, tile_area(output), x, y) : -1;
    if (tile < 0) {
        hide_snap_preview(server);
        return true;
    }
    const struct custom_tile_box b = custom_tiles_window_box(&layout->tiles, tile, tile_area(output));
    show_snap_preview(server, (struct wlr_box){b.x, b.y, b.width, b.height});
    server->custom_snap_tile = tile;
    server->custom_snap_output = output;
    return true;
}

static void update_snap_preview(struct server *server) {
    if (update_custom_snap(server)) return;
    struct output *output = NULL;
    const struct tiling_drag_zone zone = settled_snap_zone(server, &output);
    const struct wlr_box area = output ? output->usable : (struct wlr_box){0};
    struct tile_box box = {area.x, area.y, area.width, area.height};
    if ((!zone.maximize && !tiling_geometry(zone.mode, box, &box)) || !output) {
        hide_snap_preview(server);
        return;
    }
    show_snap_preview(server, (struct wlr_box){box.x, box.y, box.width, box.height});
}

static void snap_released_window(struct server *server) {
    struct window *window = server->grabbed_window;
    hide_snap_preview(server);
    // Released with Shift held: into the custom tile under the pointer.
    if (update_custom_snap(server)) {
        hide_snap_preview(server);
        if (server->custom_snap_tile >= 0) {
            tile_window_custom(window, server->custom_snap_output, server->custom_snap_tile);
        }
        server->custom_snap_tile = -1;
        server->custom_snap_output = NULL;
        return;
    }
    struct output *output = NULL;
    const struct tiling_drag_zone zone = settled_snap_zone(server, &output);
    server->snap_zone = (struct tiling_drag_zone){0};
    if (!output) {
        return;
    }
    if (zone.mode) {
        tile_window_on(window, zone.mode, output);
    } else if (zone.maximize) {
        const struct wlr_box box = window_layout_box(window);
        position_window(window, output->usable.x + (output->usable.width - box.width) / 2, output->usable.y);
        maximize_window(window, true);
    }
}

// KWin's mouse commands (piece E of tracker #1017; Window::performMousePressCommand), run by the compositor for
// Meta+button on a window and, later, for titlebar clicks. Returns whether the command did something.
static bool run_mouse_command(struct server *server, struct window *window, enum window_mouse_command command) {
    switch (command) {
    case WINDOW_MOUSE_RAISE:
        raise_window(window);
        return true;
    case WINDOW_MOUSE_LOWER:
        lower_window(window);
        return true;
    case WINDOW_MOUSE_TOGGLE_RAISE_AND_LOWER:
        if (window_on_top(window)) {
            lower_window(window);
        } else {
            raise_window(window);
        }
        return true;
    case WINDOW_MOUSE_ACTIVATE:
    case WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK:
        server->focus_without_raise = true;
        focus_window(server, window);
        server->focus_without_raise = false;
        return true;
    case WINDOW_MOUSE_ACTIVATE_AND_RAISE:
    case WINDOW_MOUSE_ACTIVATE_RAISE_AND_PASS_CLICK:
    case WINDOW_MOUSE_ACTIVATE_RAISE_ON_RELEASE_AND_PASS_CLICK:
        focus_window(server, window);
        return true;
    case WINDOW_MOUSE_ACTIVATE_AND_LOWER:
        server->focus_without_raise = true;
        focus_window(server, window);
        server->focus_without_raise = false;
        lower_window(window);
        return true;
    case WINDOW_MOUSE_MINIMIZE:
        minimize_window(window);
        return true;
    case WINDOW_MOUSE_CLOSE:
        if (window->not_closeable) return false;
        window->ops->request_close(window);
        return true;
    case WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE:
    case WINDOW_MOUSE_MOVE:
        if (window->fullscreen || window->maximized || server->grabbed_window) return false;
        if (command == WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE) focus_window(server, window);
        return grab_window_now(window);
    case WINDOW_MOUSE_ACTIVATE_RAISE_AND_RESIZE:
    case WINDOW_MOUSE_RESIZE: {
        if (window->fullscreen || window->maximized || server->grabbed_window) return false;
        if (command == WINDOW_MOUSE_ACTIVATE_RAISE_AND_RESIZE) focus_window(server, window);
        const struct wlr_box box = window_layout_box(window);
        const uint32_t edges = window_resize_edges_at(server->cursor->x - box.x, server->cursor->y - box.y,
            box.width, box.height);
        if (!grab_window_now(window)) return false;
        start_window_resize(window, edges);
        return true;
    }
    case WINDOW_MOUSE_OPERATIONS_MENU:
        show_window_menu(server, window, (int)server->cursor->x, (int)server->cursor->y);
        return server->window_menu_open;
    case WINDOW_MOUSE_OPACITY_MORE:    // opacity belongs to piece F's effects
    case WINDOW_MOUSE_OPACITY_LESS:
    case WINDOW_MOUSE_NOTHING:
        return false;
    }
    return false;
}

// A titlebar double click or a maximize-button click, as kwinrc names them ([Windows]
// TitlebarDoubleClickCommand, MaximizeButton*ClickCommand; Options::WindowOperation). For piece I's titlebars:
// run_window_operation(window, server->window_options.titlebar_double_click) and, for titlebar presses,
// run_mouse_command(server, window, command_active_titlebar[button] or command_inactive_titlebar[button]).
static bool run_window_operation(struct window *window, enum window_operation operation) __attribute__((unused));
static bool run_window_operation(struct window *window, enum window_operation operation) {
    struct server *server = window->server;
    switch (operation) {
    case WINDOW_OP_MAXIMIZE:
        if (!window->ops->set_maximized || window->fullscreen) return false;
        maximize_window(window, !window->maximized);
        return true;
    case WINDOW_OP_MINIMIZE:
        minimize_window(window);
        return true;
    case WINDOW_OP_CLOSE:
        if (window->not_closeable) return false;
        window->ops->request_close(window);
        return true;
    case WINDOW_OP_LOWER:
        lower_window(window);
        return true;
    case WINDOW_OP_MOVE:
        return run_mouse_command(server, window, WINDOW_MOUSE_MOVE);
    case WINDOW_OP_RESIZE:
        return run_mouse_command(server, window, WINDOW_MOUSE_RESIZE);
    case WINDOW_OP_ON_ALL_DESKTOPS:
        set_window_desktops(window, window_desktops_set_on_all(window->desktops,
            !window_desktops_on_all(window->desktops), server->workspace), false);
        return true;
    case WINDOW_OP_MAXIMIZE_VERTICAL:   // Lavender maximizes both ways at once; one-way maximize is not built yet
    case WINDOW_OP_MAXIMIZE_HORIZONTAL:
    case WINDOW_OP_NONE:
        return false;
    }
    return false;
}

// Meta+left drag moves, Meta+middle click raises or lowers, Meta+right drag resizes ([MouseBindings]
// CommandAllKey, CommandAll1-3). The press and its release stay with the compositor, as in KWin.
static bool window_command_press(struct server *server, uint32_t button) {
    const int index = button == BTN_LEFT ? 0 : button == BTN_MIDDLE ? 1 : button == BTN_RIGHT ? 2 : -1;
    if (index < 0 || server->locked || server->grabbed_window || server->policy_button
            || wlr_seat_pointer_has_grab(server->seat)) {
        return false;
    }
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
    const uint32_t modifiers = keyboard ? wlr_keyboard_get_modifiers(keyboard)
        & (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT | WLR_MODIFIER_ALT | WLR_MODIFIER_CTRL) : 0;
    const uint32_t wanted = server->window_options.command_all_key == WINDOW_KEY_META
        ? WLR_MODIFIER_LOGO : WLR_MODIFIER_ALT;
    if (modifiers != wanted) {
        return false;
    }
    struct wlr_surface *surface = NULL;
    double sx, sy;
    struct focus_target *target = pointer_target(server, &surface, &sx, &sy);
    struct window *window = target ? target->window : NULL;
    if (!window || !window->surface->mapped || !window_visible(window)) {
        return false;
    }
    const enum window_mouse_command command = server->window_options.command_all[index];
    if (!window_mouse_command_consumes(command, keyboard_focused_window(server) == window)) {
        return false;
    }
    if (!run_mouse_command(server, window, command)) {
        return false;
    }
    server->policy_button = button;
    return true;
}

// Focus that follows the pointer ([Windows] FocusPolicy other than ClickToFocus): the window under the pointer
// gets focus after DelayFocusInterval, without being raised unless AutoRaise is on (then after
// AutoRaiseInterval). With FocusStrictlyUnderMouse, the desktop under the pointer takes focus from windows.
static int raise_timer_elapsed(void *data) {
    struct server *server = data;
    struct window *window = server->raise_pending;
    server->raise_pending = NULL;
    if (window && window_visible(window) && keyboard_focused_window(server) == window) {
        raise_window(window);
    }
    return 0;
}

static void focus_from_pointer(struct server *server, struct window *window) {
    server->focus_without_raise = true;
    focus_window(server, window);
    server->focus_without_raise = false;
    if (!server->window_options.auto_raise) return;
    if (server->window_options.auto_raise_interval_ms <= 0) {
        raise_window(window);
        return;
    }
    if (!server->raise_timer) {
        server->raise_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
            raise_timer_elapsed, server);
    }
    if (server->raise_timer) {
        server->raise_pending = window;
        wl_event_source_timer_update(server->raise_timer, server->window_options.auto_raise_interval_ms);
    }
}

static bool pointer_focus_allowed(struct server *server) {
    return window_focus_follows_pointer(server->window_options.focus_policy) && !server->locked
        && !server->focused_layer && !prompt_up(server) && !server->grabbed_window
        && !wlr_seat_pointer_has_grab(server->seat) && server->seat->pointer_state.button_count == 0;
}

static int focus_timer_elapsed(void *data) {
    struct server *server = data;
    struct window *window = server->focus_pending;
    server->focus_pending = NULL;
    if (!window || !pointer_focus_allowed(server) || !window_visible(window)) return 0;
    struct wlr_surface *surface = NULL;
    double sx, sy;
    struct focus_target *target = pointer_target(server, &surface, &sx, &sy);
    if (target && target->window == window && keyboard_focused_window(server) != window) {
        focus_from_pointer(server, window);
    }
    return 0;
}

static void focus_follows_pointer(struct server *server, struct focus_target *target) {
    if (!pointer_focus_allowed(server)) {
        return;
    }
    struct window *window = target ? target->window : NULL;
    if (window && (!window->surface->mapped || !window_visible(window))) {
        window = NULL;
    }
    struct window *focused = keyboard_focused_window(server);
    if (!window) {
        server->focus_pending = NULL;
        if (!target && focused && server->window_options.focus_policy == WINDOW_FOCUS_STRICTLY_UNDER_MOUSE) {
            set_window_activated(focused, false);
            wlr_seat_keyboard_notify_clear_focus(server->seat);
        }
        return;
    }
    if (window == focused) {
        server->focus_pending = NULL;
        return;
    }
    if (server->focus_pending == window) {
        return;
    }
    if (server->window_options.delay_focus_interval_ms <= 0) {
        server->focus_pending = NULL;
        focus_from_pointer(server, window);
        return;
    }
    if (!server->focus_timer) {
        server->focus_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
            focus_timer_elapsed, server);
    }
    if (server->focus_timer) {
        server->focus_pending = window;
        wl_event_source_timer_update(server->focus_timer, server->window_options.delay_focus_interval_ms);
    }
}

static void cursor_button(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, button);
    note_input_activity(server);
    server->last_input_touch = false;
    struct wlr_pointer_button_event *event = data;
    kglobalaccel_host_cancel_modifier_only(server->kglobalaccel); // Meta+click is not a Meta tap
    if (event->state == WL_POINTER_BUTTON_STATE_RELEASED && keyboard_a11y_pointer_released(server->keyboard_a11y)) {
        wl_event_loop_add_idle(wl_display_get_event_loop(server->display), keyboard_a11y_idle, server);
    }
    if (prompt_up(server)) {
        if (event->state == WL_POINTER_BUTTON_STATE_PRESSED && event->button == BTN_LEFT) {
            prompt_press(server, server->cursor->x, server->cursor->y);
        }
        return;
    }
    if (shot_pick_up(server)) {
        shot_pick_press(server, event->button, event->state == WL_POINTER_BUTTON_STATE_PRESSED);
        return;
    }
    // The overview takes every button while open, and the releases of buttons pressed in it.
    const uint32_t overview_bit = event->button >= BTN_LEFT && event->button < BTN_LEFT + 32
        ? 1u << (event->button - BTN_LEFT) : 0;
    const bool overview_open_now = overview_current_mode(server->overview) != OVERVIEW_CLOSED;
    if (overview_bit && (overview_open_now || (event->state == WL_POINTER_BUTTON_STATE_RELEASED
            && (server->overview_buttons & overview_bit)))) {
        const bool pressed = event->state == WL_POINTER_BUTTON_STATE_PRESSED;
        if (pressed) server->overview_buttons |= overview_bit;
        else server->overview_buttons &= ~overview_bit;
        if (overview_open_now) {
            overview_pointer_button(server->overview, server->cursor->x, server->cursor->y, event->button, pressed);
        }
        if (overview_current_mode(server->overview) == OVERVIEW_CLOSED && !server->overview_buttons) {
            pointer_motion(server, event->time_msec);
        }
        return;
    }
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED) {
        input_method_press(server, server->seat->pointer_state.focused_surface);   // tracker #1017, piece G
        server->super_tap_device = NULL;
        cancel_switcher(server);
    }
    if (window_menu_button(server, event)) {
        return;
    }
    if (tile_editor_button_event(server, event)) {
        return;
    }
    if (server->picking_window && event->state == WL_POINTER_BUTTON_STATE_PRESSED) {
        finish_window_pick(server, event->button == BTN_LEFT);
        server->policy_button = event->button;
        return;
    }
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED && server->menu_grab && server->grabbed_window) {
        snap_released_window(server);
        finish_window_grab(server);
        server->policy_button = event->button;
        return;
    }
    if (event->state == WL_POINTER_BUTTON_STATE_RELEASED && server->policy_button
            && server->policy_button == event->button) {
        server->policy_button = 0;
        if (server->grabbed_window) {
            snap_released_window(server);
            finish_window_grab(server);
        }
        pointer_motion(server, event->time_msec);
        return;
    }
    // Buttons on a decoration frame go to the decoration (DecorationEventFilter::pointerButton).
    if (event->state == WL_POINTER_BUTTON_STATE_RELEASED && server->decoration_press_window) {
        struct window *window = server->decoration_press_window;
        if (server->decoration_buttons > 0) server->decoration_buttons--;
        if (server->decoration_buttons == 0) server->decoration_press_window = NULL;
        decoration_pointer_button(window->decoration, event->button, false, event->time_msec,
            seat_modifiers(server));
        if (server->grabbed_window == window && event->button == BTN_LEFT) {
            snap_released_window(server);
            finish_window_grab(server);
            decoration_grab_ended(window->decoration);
        }
        pointer_motion(server, event->time_msec);
        return;
    }
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED && window_command_press(server, event->button)) {
        return;
    }
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED && !wlr_seat_pointer_has_grab(server->seat)
            && !server->grabbed_window
            && (server->decoration_press_window || server->seat->pointer_state.button_count == 0)) {
        struct window *window = server->decoration_press_window;
        if (!window) {
            double fx, fy;
            pointer_motion(server, event->time_msec);
            window = decoration_at(server, server->cursor->x, server->cursor->y, &fx, &fy);
            if (window) {
                window->decoration_press_active = keyboard_focused_window(server) == window;
                focus_window(server, window);
            }
        }
        if (window && window->decoration) {
            server->decoration_press_window = window;
            server->decoration_buttons++;
            decoration_pointer_button(window->decoration, event->button, true, event->time_msec,
                seat_modifiers(server));
            return;
        }
    }
#if WLR_HAS_XWAYLAND
    struct window *press_window = NULL;
#endif
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED &&
            !wlr_seat_pointer_has_grab(server->seat) && server->seat->pointer_state.button_count == 0) {
        pointer_motion(server, event->time_msec);
        struct wlr_surface *surface = NULL;
        double sx, sy;
        struct focus_target *target = pointer_target(server, &surface, &sx, &sy);
        server->focus_without_raise = !server->window_options.click_raise
            && window_focus_follows_pointer(server->window_options.focus_policy);
        focus_input_target(server, target, surface);
        server->focus_without_raise = false;
#if WLR_HAS_XWAYLAND
        if (event->button == BTN_LEFT && !server->locked && !server->grabbed_window && target && target->window
                && !server->seat->pointer_state.button_count && target->window->xsurface && surface
                && wlr_surface_get_root_surface(surface) == target->window->surface
                && server->seat->pointer_state.focused_surface == surface) {
            press_window = target->window;
        }
#endif
    }
    const uint32_t serial = wlr_seat_pointer_notify_button(server->seat,
        event->time_msec, event->button, event->state);
    xwayland_listen_set_client(server->xwayland_listen, xwayland_client(server));   // piece K, K25
    xwayland_listen_button(server->xwayland_listen, event->time_msec, event->button,
        event->state == WL_POINTER_BUTTON_STATE_PRESSED, xwayland_sharing_allowed(server));
    bool finish_grab = server->seat->pointer_state.button_count == 0;
#if WLR_HAS_XWAYLAND
    if (event->button == BTN_LEFT) {
        server->xwayland_press_window = serial ? press_window : NULL;
        server->xwayland_press_serial = serial;
        if (event->state == WL_POINTER_BUTTON_STATE_RELEASED && server->grabbed_window
                && server->grabbed_window->xsurface) {
            finish_grab = true;
        }
    }
#else
    (void)serial;
#endif
    if (server->grabbed_window && finish_grab) {
        snap_released_window(server);
        finish_window_grab(server);
    }
    if (event->state == WL_POINTER_BUTTON_STATE_RELEASED &&
            !wlr_seat_pointer_has_grab(server->seat)) {
        pointer_motion(server, event->time_msec);
    }
}

static void cursor_axis(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, axis);
    note_input_activity(server);
    struct wlr_pointer_axis_event *event = data;
    kglobalaccel_host_cancel_modifier_only(server->kglobalaccel);
    if (prompt_up(server) || shot_pick_up(server) || overview_current_mode(server->overview) != OVERVIEW_CLOSED) {
        return;
    }
    // Workspace switches clear pointer focus even if the cursor stays still.
    if (!server->seat->pointer_state.focused_surface &&
            server->seat->pointer_state.button_count == 0 &&
            !wlr_seat_pointer_has_grab(server->seat)) {
        pointer_motion(server, event->time_msec);
    }
    if (server->decoration_pointer_window && !server->seat->pointer_state.focused_surface
            && !wlr_seat_pointer_has_grab(server->seat)) {
        decoration_pointer_axis(server->decoration_pointer_window->decoration,
            event->orientation == WL_POINTER_AXIS_HORIZONTAL_SCROLL, event->delta, event->time_msec);
        return;
    }
    // KWin's per-device scroll speed (libinput events.cpp scrollValue): both the delta and the v120 steps.
    const double scroll_factor = kwin_input_devices_scroll_factor(server->input_devices, &event->pointer->base);
    wlr_seat_pointer_notify_axis(server->seat, event->time_msec, event->orientation,
        event->delta * scroll_factor, (int32_t)lround(event->delta_discrete * scroll_factor), event->source,
        event->relative_direction);
}

// Touchpad gestures. Pinch, hold and swipes with other finger counts go to the
// focused client (pinch zoom, browser back and forward); three fingers move
// between workspaces: left for the next one, right for the previous one.
#define WORKSPACE_SWIPE_FINGERS 3
#define WORKSPACE_SWIPE_DISTANCE 60.0

static void gesture_swipe_begin(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, swipe_begin);
    const struct wlr_pointer_swipe_begin_event *event = data;
    note_input_activity(server);
    server->swipe_travel = 0;
    server->swipe_consumed = event->fingers == WORKSPACE_SWIPE_FINGERS && !server->locked;
    // Four fingers belong to the overview (piece C).
    server->overview_swipe = event->fingers == 4 && server->overview && !server->locked;
    server->overview_swipe_dy = 0;
    if (server->overview_swipe) return;
    if (!server->swipe_consumed) {
        wlr_pointer_gestures_v1_send_swipe_begin(server->pointer_gestures, server->seat,
            event->time_msec, event->fingers);
    }
}

static void gesture_swipe_update(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, swipe_update);
    const struct wlr_pointer_swipe_update_event *event = data;
    if (server->overview_swipe) {
        server->overview_swipe_dy += event->dy;
        return;
    }
    if (server->swipe_consumed) {
        server->swipe_travel += event->dx;
        return;
    }
    wlr_pointer_gestures_v1_send_swipe_update(server->pointer_gestures, server->seat,
        event->time_msec, event->dx, event->dy);
}

static void gesture_swipe_end(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, swipe_end);
    const struct wlr_pointer_swipe_end_event *event = data;
    if (server->overview_swipe) {
        // KWin's overview: up opens Overview, up again Grid View; down steps back, and opens Grid View when closed.
        server->overview_swipe = false;
        if (event->cancelled || server->locked) return;
        const enum overview_mode mode = overview_current_mode(server->overview);
        if (server->overview_swipe_dy <= -WORKSPACE_SWIPE_DISTANCE) {
            if (mode == OVERVIEW_CLOSED) open_overview(server, OVERVIEW_OVERVIEW);
            else if (mode == OVERVIEW_OVERVIEW) open_overview(server, OVERVIEW_GRID);
        } else if (server->overview_swipe_dy >= WORKSPACE_SWIPE_DISTANCE) {
            if (mode == OVERVIEW_CLOSED) open_overview(server, OVERVIEW_GRID);
            else if (mode == OVERVIEW_GRID) open_overview(server, OVERVIEW_OVERVIEW);
            else overview_close(server->overview);
            if (overview_current_mode(server->overview) == OVERVIEW_CLOSED) pointer_motion(server, event->time_msec);
        }
        return;
    }
    if (!server->swipe_consumed) {
        wlr_pointer_gestures_v1_send_swipe_end(server->pointer_gestures, server->seat,
            event->time_msec, event->cancelled);
        return;
    }
    server->swipe_consumed = false;
    if (event->cancelled || server->locked) {
        return;
    }
    if (server->swipe_travel <= -WORKSPACE_SWIPE_DISTANCE) {
        select_workspace(server, server->workspace + 1, false);
    } else if (server->swipe_travel >= WORKSPACE_SWIPE_DISTANCE && server->workspace > 0) {
        select_workspace(server, server->workspace - 1, false);
    }
}

static void gesture_pinch_begin(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, pinch_begin);
    const struct wlr_pointer_pinch_begin_event *event = data;
    note_input_activity(server);
    wlr_pointer_gestures_v1_send_pinch_begin(server->pointer_gestures, server->seat,
        event->time_msec, event->fingers);
}

static void gesture_pinch_update(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, pinch_update);
    const struct wlr_pointer_pinch_update_event *event = data;
    wlr_pointer_gestures_v1_send_pinch_update(server->pointer_gestures, server->seat,
        event->time_msec, event->dx, event->dy, event->scale, event->rotation);
}

static void gesture_pinch_end(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, pinch_end);
    const struct wlr_pointer_pinch_end_event *event = data;
    wlr_pointer_gestures_v1_send_pinch_end(server->pointer_gestures, server->seat,
        event->time_msec, event->cancelled);
}

static void gesture_hold_begin(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, hold_begin);
    const struct wlr_pointer_hold_begin_event *event = data;
    note_input_activity(server);
    wlr_pointer_gestures_v1_send_hold_begin(server->pointer_gestures, server->seat,
        event->time_msec, event->fingers);
}

static void gesture_hold_end(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, hold_end);
    const struct wlr_pointer_hold_end_event *event = data;
    wlr_pointer_gestures_v1_send_hold_end(server->pointer_gestures, server->seat,
        event->time_msec, event->cancelled);
}

static void cursor_frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, frame);
    wlr_seat_pointer_notify_frame(server->seat);
}

static bool client_controls_cursor(const struct server *server, const struct wlr_seat_client *client) {
    return (!server->locked || client->client == server->lock_client)
        && server->seat->pointer_state.focused_client == client;
}

static bool grant_activation_token(struct server *server, struct wlr_xdg_activation_token_v1 *token) {
    if (server->locked || token->seat != server->seat || !token->surface) {
        return false;
    }
    struct wlr_surface *keyboard = server->seat->keyboard_state.focused_surface;
    struct wlr_surface *pointer = server->seat->pointer_state.focused_surface;
    if (token->surface != keyboard && token->surface != pointer) {
        return false;
    }
    struct wl_client *client = wl_resource_get_client(token->surface->resource);
    struct wlr_seat_client *seat_client = wlr_seat_client_for_wl_client(server->seat, client);
    return seat_client && wlr_seat_client_validate_event_serial(seat_client, token->serial);
}

static void new_activation_token(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_activation_token);
    struct wlr_xdg_activation_token_v1 *token = data;
    const bool granted = grant_activation_token(server, token);
    if (granted) {
        token->data = server;
    }
    // Launch feedback (KWin's startup feedback): for a token carabiner grants, and for every token the shell
    // asks for when it launches an app (KWin treats the shell as privileged the same way).
    const bool from_shell = token->surface && server->panel_client
        && wl_resource_get_client(token->surface->resource) == server->panel_client;
    if (!server->locked && token->app_id && (granted || from_shell)) {
        launch_session_start(server->launch, token->app_id, wlr_xdg_activation_token_v1_get_name(token));
    }
}

static void request_activation(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, request_activation);
    const struct wlr_xdg_activation_v1_request_activate_event *event = data;
    launch_session_token_used(server->launch, wlr_xdg_activation_token_v1_get_name(event->token));
    if (server->locked || exclusive_layer(server) || event->token->data != server || !event->surface->mapped) {
        return;
    }
    struct wlr_xdg_toplevel *toplevel = wlr_xdg_toplevel_try_from_wlr_surface(event->surface);
    struct wlr_scene_tree *contents = toplevel ? toplevel->base->data : NULL;
    const struct focus_target *target = contents ? contents->node.parent->node.data : NULL;
    struct window *window = target ? target->window : NULL;
    if (window && window_on_current_desktop(window)) {
        restore_window(window);
        focus_window(server, window);
    }
}

static void set_cursor(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, set_cursor);
    struct wlr_seat_pointer_request_set_cursor_event *event = data;
    if (client_controls_cursor(server, event->seat_client)) {
        wlr_cursor_set_surface(server->cursor, event->surface, event->hotspot_x, event->hotspot_y);
    }
}

static void set_cursor_shape(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, set_cursor_shape);
    const struct wlr_cursor_shape_manager_v1_request_set_shape_event *event = data;
    if ((event->device_type == WLR_CURSOR_SHAPE_MANAGER_V1_DEVICE_TYPE_POINTER
                && client_controls_cursor(server, event->seat_client))
            || (event->device_type == WLR_CURSOR_SHAPE_MANAGER_V1_DEVICE_TYPE_TABLET_TOOL
                && client_has_pen(event->tablet_tool, event->seat_client))) {
        wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, wlr_cursor_shape_v1_name(event->shape));
    }
}

static void set_selection(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, set_selection);
    struct wlr_seat_request_set_selection_event *event = data;
    if (!server->locked) {
        wlr_seat_set_selection(server->seat, event->source, event->serial);
    }
}

static void set_primary_selection(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, set_primary_selection);
    const struct wlr_seat_request_set_primary_selection_event *event = data;
    if (!server->locked) {
        wlr_seat_set_primary_selection(server->seat, event->source, event->serial);
    }
}

static void request_start_drag(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, request_start_drag);
    const struct wlr_seat_request_start_drag_event *event = data;
    if (!server->locked && !server->grabbed_window && !wlr_seat_pointer_has_grab(server->seat)
            && event->origin
            && wlr_seat_validate_pointer_grab_serial(server->seat, event->origin, event->serial)) {
        wlr_seat_start_pointer_drag(server->seat, event->drag, event->serial);
    } else {
        wlr_data_source_destroy(event->drag->source);
    }
}

static void drag_icon_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, drag_icon_destroy);
    server->drag_icon = NULL;
    wl_list_remove(&server->drag_icon_destroy.link);
}

static void start_drag(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, start_drag);
    const struct wlr_drag *drag = data;
    if (!drag->icon || server->drag_icon) {
        return;
    }
    server->drag_icon = wlr_scene_drag_icon_create(server->layers[DRAG_ICON], drag->icon);
    if (server->drag_icon) {
        listen_wayland(&server->drag_icon->node.events.destroy, &server->drag_icon_destroy, drag_icon_destroy);
        wlr_scene_node_set_position(&server->drag_icon->node,
            layout_coordinate(server->cursor->x), layout_coordinate(server->cursor->y));
    }
}

static void screensaver_inhibit_changed(void *data, bool inhibited) {
    struct server *server = data;
    server->screensaver_inhibited = inhibited;
    update_idle_inhibition(server);
}

static void screensaver_lock(void *data) {
    struct server *server = data;
    if (!server->locked && server->locker) {
        start_child(server, server->locker, LOCKER_CHILD);
    }
}

static void screensaver_activity(void *data) {
    note_input_activity(data);
}

static uint64_t screensaver_idle_ms(void *data) {
    const struct server *server = data;
    const uint64_t now = activity_clock_ms();
    return now > server->last_activity_ms ? now - server->last_activity_ms : 0;
}

static void shell_lock_request(struct wl_client *client, struct wl_resource *resource) {
    struct server *server = wl_resource_get_user_data(resource);
    if (client == server->panel_client && server->private_desktop_session && server->locker) {
        start_child(server, server->locker, LOCKER_CHILD);
    }
}

static const struct mytop_shell_lock_v1_interface shell_lock_requests = {
    .lock = shell_lock_request,
};

static void destroy_shell_lock_resource(struct wl_resource *resource) {
    wl_list_remove(wl_resource_get_link(resource));
}

static void bind_shell_lock(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct server *server = data;
    if (client != server->panel_client) {
        wl_client_post_implementation_error(client, "Mytop shell lock is restricted to the private desktop session");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &mytop_shell_lock_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &shell_lock_requests, server, destroy_shell_lock_resource);
    wl_list_insert(&server->shell_lock_resources, wl_resource_get_link(resource));
    if (version >= MYTOP_SHELL_LOCK_V1_ACTIVE_SINCE_VERSION) {
        mytop_shell_lock_v1_send_active(resource, server->locked);
    }
}

static bool compartment_view_global(const struct wl_global *global) {
    const char *name = wl_global_get_interface(global)->name;
    const char *const allowed[] = {
        "wl_compositor", "wl_subcompositor", "wl_shm", "wl_output", "wl_seat",
        "xdg_wm_base", "zxdg_decoration_manager_v1", "zxdg_output_manager_v1",
        "wp_viewporter", "wp_fractional_scale_manager_v1",
    };
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        if (strcmp(name, allowed[i]) == 0) return true;
    }
    return false;
}

static bool filter_global(const struct wl_client *client, const struct wl_global *global, void *data) {
    const struct server *server = data;
    if (!server->headless_host && global == server->host_outputs) return false;
    if (!server->headless_host && ((server->host_screencopy && global == server->host_screencopy->global)
            || (server->host_pointer && global == server->host_pointer->global)
            || (server->host_keyboard && global == server->host_keyboard->global))) return false;
    bool host_visible = false;
    if (headless_host_filter_global(server->headless_host, client, global, server->locked, &host_visible)) {
        return host_visible;
    }
    bool screenshot_visible = false;
    if (kwin_screenshot_filter_global(server->kwin_screenshot, client, global, &screenshot_visible)) {
        return screenshot_visible;
    }
    for (size_t i = 0; i < MAX_COMPARTMENT_VIEWS; i++) {
        if (client == server->compartment_views[i].client) {
            return compartment_view_global(global);
        }
    }
    // The screenshot helper's private connection sees the capture globals and
    // the outputs, and nothing else; nobody else sees the capture globals.
    const bool screenshot_global = (server->screenshot_source && global == server->screenshot_source->global)
        || (server->screenshot_copy && global == server->screenshot_copy->global);
    if (server->screenshot_client && client == server->screenshot_client) {
        const struct wl_interface *interface = wl_global_get_interface(global);
        return !server->locked && (screenshot_global || interface == &wl_output_interface
            || interface == &wl_shm_interface);
    }
    if (screenshot_global) {
        return false;
    }
    bool input_method_visible = false;
    if (input_method_v1_filter_global(server->input_method, client, global, &input_method_visible)
            || input_panel_filter_global(server->input_panel, client, global, &input_method_visible)) {
        return input_method_visible;
    }
    bool plasma_shell_visible = false;
    if (plasma_shell_filter_global(server->plasma_shell, client, global, &plasma_shell_visible)) {
        return plasma_shell_visible;
    }
    bool activation_feedback_visible = false;
    if (activation_feedback_filter_global(server->activation_feedback, client, global, &activation_feedback_visible)) {
        return activation_feedback_visible;
    }
    bool output_management_visible = false;
    if (output_management_filter_global(server->output_management, client, global, &output_management_visible)) {
        return output_management_visible;
    }
    bool portal_global = (server->portal_output_source && global == server->portal_output_source->global)
        || (server->portal_copy && global == server->portal_copy->global)
        || global == server->portal_indicator_manager;
    if (server->portal_client && client == server->portal_client) {
        const struct wl_interface *interface = wl_global_get_interface(global);
        return !server->locked && (portal_global || global == server->output_manager->global
            || interface == &wl_output_interface || interface == &wl_shm_interface);
    }
    if (portal_global) {
        return false;
    }
    bool capture_client = false;
    for (size_t i = 0; i < server->share_count; i++) {
        const struct window_capture *capture = server->shares[i].capture;
        const bool owns_capture = window_capture_is_client(capture, client);
        if (window_capture_controls_global(capture, global)) {
            return !server->locked && owns_capture;
        }
        capture_client |= owns_capture;
    }
    if (capture_client) {
        return !server->locked && wl_global_get_interface(global) == &wl_shm_interface;
    }
#if WLR_HAS_XWAYLAND
    if (server->xwayland && server->xwayland->shell_v1 && global == server->xwayland->shell_v1->global) {
        return server->xwayland->server && client == server->xwayland->server->client;
    }
#endif
    if (server->lock_manager && global == server->lock_manager->global) {
        return client == server->lock_client;
    }
    // Clipboard watching reads every selection, so only the shell may have it.
    if ((server->data_control_global && global == server->data_control_global)
            || (server->ext_data_control_global && global == server->ext_data_control_global)) {
        return client == server->panel_client && server->private_desktop_session && !server->locked;
    }
    bool keyboard_visible = false;
    if (virtual_keyboard_filter_global(server->virtual_keyboard, client, global, &keyboard_visible)) {
        return keyboard_visible;
    }
    bool form_factor_visible = false;
    if (form_factor_filter_global(server->form_factor, client, global, &form_factor_visible)) {
        return form_factor_visible;
    }
    if (global == server->shell_lock_global) {
        return client == server->panel_client;
    }
    bool shortcuts_visible = false;
    if (global_shortcuts_filter_global(server->global_shortcuts, client, global, &shortcuts_visible)) {
        return shortcuts_visible;
    }
    if (global == workspace_server_global(server->workspaces)) {
        return client == server->panel_client;
    }
    if (server->taskbar && global == server->taskbar->global) {
        return client == server->panel_client;
    }
    return true;
}

static void lock_client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, lock_client_destroy);
    server->lock_client = NULL;
    wl_list_remove(&server->lock_client_destroy.link);
}

static struct wl_client *attach_private_client(struct wl_display *display, int fd, const char *option) {
    struct sockaddr_storage peer;
    socklen_t peer_size = sizeof(peer);
    int type;
    socklen_t type_size = sizeof(type);
    if (getpeername(fd, (struct sockaddr *)&peer, &peer_size) < 0 || peer.ss_family != AF_UNIX
            || getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &type_size) < 0 || type != SOCK_STREAM
            || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        wlr_log(WLR_ERROR, "%s needs a connected Unix stream socket", option);
        close(fd);
        return NULL;
    }
    struct wl_client *client = wl_client_create(display, fd);
    if (!client) {
        close(fd);
    }
    return client;
}

static void compartment_view_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct compartment_view *view = wl_container_of(listener, view, destroy);
    view->client = NULL;
    finish_compartment_start(view, "unavailable");
    if (view->window) {
        struct window_share *share = share_for_window(view->server, view->window);
        if (share) stop_capture(share);
    }
    if (view->pid > 0) kill(-view->pid, SIGKILL);
    wl_list_remove(&view->destroy.link);
}

static bool attach_compartment_view(struct server *server, struct compartment_view *view) {
    const int fd = view->fd;
    view->fd = -1;
    view->server = server;
    view->client = attach_private_client(server->display, fd, "--compartment-view-fd");
    if (!view->client) return false;
    view->destroy.notify = compartment_view_destroyed;
    wl_client_add_destroy_listener(view->client, &view->destroy);
    return true;
}

static int compartment_start_timeout(void *data) {
    struct compartment_view *view = data;
    finish_compartment_start(view, "timeout");
    if (view->pid > 0) kill(-view->pid, SIGKILL);
    return 0;
}

static const char *start_compartment_view(struct server *server, char *id, char *uuid, char *execution,
        bool serial, const struct sockaddr_un *sender, socklen_t sender_size) {
    struct compartment_view *view = NULL;
    for (size_t i = server->compartment_view_count; i < MAX_COMPARTMENT_VIEWS; i++) {
        struct compartment_view *slot = &server->compartment_views[i];
        if (slot->pid && slot->serial == serial && strcmp(slot->id, id) == 0 &&
                strcmp(slot->uuid, uuid) == 0 && strcmp(slot->execution, execution) == 0) {
            return "duplicate";
        }
        if (!view && !slot->pid && !slot->client && !slot->window) {
            view = slot;
        }
    }
    if (!view) {
        return "busy";
    }
    struct child_process *child = calloc(1, sizeof(*child));
    if (!child) return "failed";
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) < 0) {
        free(child);
        return "failed";
    }
    view->fd = pair[0];
    if (!attach_compartment_view(server, view)) {
        close(pair[1]);
        free(child);
        return "failed";
    }
    char *command[6] = {(char *)server->compartment_viewer};
    size_t next = 1;
    if (serial) command[next++] = "--serial";
    command[next++] = id;
    command[next++] = uuid;
    command[next] = execution;
    const int result = spawn_session_client(&child->pid, command, NULL, NULL, pair[0], pair[1], true);
    close(pair[1]);
    if (result) {
        wl_client_destroy(view->client);
        free(child);
        wlr_log(WLR_ERROR, "Could not start the compartment viewer: %s", strerror(result));
        return "failed";
    }
    view->pid = child->pid;
    snprintf(view->id, sizeof(view->id), "%s", id);
    snprintf(view->uuid, sizeof(view->uuid), "%s", uuid);
    snprintf(view->execution, sizeof(view->execution), "%s", execution);
    view->serial = serial;
    child->compartment_view = view;
    wl_list_insert(&server->children, &child->link);
    if (sender_size) {
        view->requester = *sender;
        view->requester_size = sender_size;
    }
    view->startup_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
        compartment_start_timeout, view);
    if (!view->startup_timer || wl_event_source_timer_update(view->startup_timer, 35000) < 0) {
        compartment_start_timeout(view);
    }
    return NULL;
}

static bool valid_compartment_request(const char *id, const char *uuid, const char *execution) {
    const char *hex = "0123456789abcdef";
    if (!id || !uuid || !execution || id[0] < 'a' || id[0] > 'z' || strlen(id) > 64
            || strlen(uuid) != 36 || strlen(execution) != 64
            || strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(id)
            || strspn(execution, hex) != 64) return false;
    for (size_t i = 0; i < 36; i++) {
        const bool separator = i == 8 || i == 13 || i == 18 || i == 23;
        if (separator ? uuid[i] != '-' : !strchr(hex, uuid[i])) return false;
    }
    return true;
}

static int handle_compartment_request(int fd, uint32_t mask, void *data) {
    struct server *server = data;
    if (!(mask & WL_EVENT_READABLE)) return 0;
    char record[176];
    union {
        struct cmsghdr alignment;
        char bytes[CMSG_SPACE(sizeof(struct ucred))];
    } control;
    struct iovec payload = {.iov_base = record, .iov_len = sizeof(record) - 1};
    struct sockaddr_un sender = {0};
    struct msghdr message = {
        .msg_name = &sender, .msg_namelen = sizeof(sender),
        .msg_iov = &payload, .msg_iovlen = 1,
        .msg_control = control.bytes, .msg_controllen = sizeof(control.bytes),
    };
    const ssize_t length = recvmsg(fd, &message, MSG_CMSG_CLOEXEC);
    if (length < 0) return 0;
    bool authenticated = false;
    bool unexpected = false;
    for (struct cmsghdr *header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level != SOL_SOCKET) {
            unexpected = true;
        } else if (header->cmsg_type == SCM_CREDENTIALS && header->cmsg_len == CMSG_LEN(sizeof(struct ucred))) {
            struct ucred credentials;
            memcpy(&credentials, CMSG_DATA(header), sizeof(credentials));
            authenticated = credentials.uid == getuid();
        } else {
            unexpected = true;
            if (header->cmsg_type == SCM_RIGHTS && header->cmsg_len >= CMSG_LEN(0)) {
                const size_t count = (header->cmsg_len - CMSG_LEN(0)) / sizeof(int);
                for (size_t i = 0; i < count; i++) {
                    int received;
                    memcpy(&received, CMSG_DATA(header) + i * sizeof(int), sizeof(received));
                    close(received);
                }
            }
        }
    }
    if (!authenticated || unexpected || (message.msg_flags & (MSG_TRUNC | MSG_CTRUNC))
            || memchr(record, '\0', length)) return 0;

    const bool can_reply = sender.sun_family == AF_UNIX && sender.sun_path[0] == '\0'
        && message.msg_namelen > offsetof(struct sockaddr_un, sun_path) + 1
        && message.msg_namelen <= sizeof(sender);
    const char *reply = server->locked ? "locked" : "invalid";
    if (!server->locked) {
        record[length] = '\0';
        char *remainder;
        char *id = strtok_r(record, " ", &remainder);
        char *uuid = strtok_r(NULL, " ", &remainder);
        char *execution = strtok_r(NULL, " ", &remainder);
        char *mode = strtok_r(NULL, " ", &remainder);
        if (valid_compartment_request(id, uuid, execution)
                && (!mode || strcmp(mode, "serial") == 0) && !strtok_r(NULL, " ", &remainder)) {
            reply = start_compartment_view(server, id, uuid, execution, mode != NULL,
                &sender, can_reply ? message.msg_namelen : 0);
        }
    }
    // Replies go only to the requester's temporary abstract socket.
    if (reply && can_reply) {
        sendto(fd, reply, strlen(reply), MSG_DONTWAIT,
            (struct sockaddr *)&sender, message.msg_namelen);
    }
    return 0;
}

static bool start_compartment_requests(struct server *server) {
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime || runtime[0] != '/') return false;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    int length = snprintf(address.sun_path, sizeof(address.sun_path), "%s/%s.compartments",
        runtime, server->display_socket);
    if (length < 0 || (size_t)length >= sizeof(address.sun_path)) return false;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    int enabled = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_PASSCRED, &enabled, sizeof(enabled)) < 0
            || bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        close(fd);
        return false;
    }
    if (chmod(address.sun_path, S_IRUSR | S_IWUSR) == 0) {
        server->compartment_requests = wl_event_loop_add_fd(wl_display_get_event_loop(server->display),
            fd, WL_EVENT_READABLE, handle_compartment_request, server);
    }
    if (!server->compartment_requests) {
        close(fd);
        unlink(address.sun_path);
        return false;
    }
    server->compartment_socket = fd;
    memcpy(server->compartment_socket_path, address.sun_path, length + 1);
    return true;
}

static bool attach_lock_client(struct server *server, int fd) {
    server->lock_client = attach_private_client(server->display, fd, "--lock-fd");
    if (!server->lock_client) {
        return false;
    }
    server->lock_client_destroy.notify = lock_client_destroyed;
    wl_client_add_destroy_listener(server->lock_client, &server->lock_client_destroy);
    return true;
}

static void stop_portal_group(struct server *server) {
    if (server->portal_pid && kill(-server->portal_pid, SIGKILL) < 0 && errno != ESRCH) {
        wlr_log(WLR_ERROR, "Could not stop the portal process group: %s", strerror(errno));
    }
}

static void stop_portal(struct server *server) {
    if (server->portal_client) {
        wl_client_destroy(server->portal_client);
    } else {
        stop_portal_group(server);
    }
}

static void portal_client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, portal_client_destroy);
    server->portal_client = NULL;
    wl_list_remove(&server->portal_client_destroy.link);
    stop_portal_group(server);
}

static void destroy_portal_indicator_object(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void release_portal_indicator(struct wl_resource *resource) {
    struct output *output = wl_resource_get_user_data(resource);
    if (--output->portal_capture_count == 0) {
        wlr_scene_node_destroy(&output->portal_indicator->node);
        output->portal_indicator = NULL;
    }
}

static const struct mytop_portal_capture_lease_v1_interface portal_lease_impl = {
    .destroy = destroy_portal_indicator_object,
};

static void begin_portal_indicator(struct wl_client *client, struct wl_resource *resource,
        uint32_t id, struct wl_resource *output_resource) {
    struct server *server = wl_resource_get_user_data(resource);
    struct output *output = output_for(server, wlr_output_from_resource(output_resource));
    if (server->locked || client != server->portal_client || !output) {
        goto denied;
    }
    struct wl_resource *lease = wl_resource_create(client, &mytop_portal_capture_lease_v1_interface, 1, id);
    if (!lease) {
        wl_client_post_no_memory(client);
        return;
    }
    if (!show_portal_indicator(output)) {
        wl_resource_destroy(lease);
        goto denied;
    }
    output->portal_capture_count++;
    wl_resource_set_implementation(lease, &portal_lease_impl, output, release_portal_indicator);
    return;

denied:
    wl_resource_post_error(resource, MYTOP_PORTAL_CAPTURE_INDICATOR_V1_ERROR_INDICATOR_UNAVAILABLE,
        "Cannot show the capture indicator on this output");
}

static const struct mytop_portal_capture_indicator_v1_interface portal_indicator_impl = {
    .destroy = destroy_portal_indicator_object,
    .begin = begin_portal_indicator,
};

static void bind_portal_indicator(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct server *server = data;
    if (client != server->portal_client || server->locked) {
        wl_client_post_implementation_error(client, "The capture indicator is only for the private portal");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &mytop_portal_capture_indicator_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &portal_indicator_impl, server, NULL);
}

static bool install_portal_capture(struct server *server) {
    server->portal_output_source = wlr_ext_output_image_capture_source_manager_v1_create(server->display, 1);
    server->portal_copy = wlr_ext_image_copy_capture_manager_v1_create(server->display, 1);
    server->portal_indicator_manager = wl_global_create(server->display,
        &mytop_portal_capture_indicator_v1_interface, 1, server, bind_portal_indicator);
    return server->portal_output_source && server->portal_copy && server->portal_indicator_manager;
}

static void start_portal(struct server *server) {
    if (!server->portal_launcher || !server->portal_copy || server->locked || server->portal_pid ||
            (server->activation_environment && !server->activation_ready)) {
        return;
    }
    struct child_process *child = calloc(1, sizeof(*child));
    if (!child) {
        wlr_log(WLR_ERROR, "Could not track the portal capture launcher");
        return;
    }
    int connection[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, connection) < 0) {
        wlr_log(WLR_ERROR, "Could not open the private portal capture socket: %s", strerror(errno));
        free(child);
        return;
    }
    server->portal_client = attach_private_client(server->display, connection[0], "--portal-capture-launcher");
    if (!server->portal_client) {
        close(connection[1]);
        free(child);
        return;
    }
    server->portal_client_destroy.notify = portal_client_destroyed;
    wl_client_add_destroy_listener(server->portal_client, &server->portal_client_destroy);
    char *command[] = {(char *)server->portal_launcher, (char *)server->portal_backend, NULL};
    int result = spawn_session_client(&child->pid, command, server->display_socket, NULL,
        connection[0], connection[1], true);
    close(connection[1]);
    if (result) {
        stop_portal(server);
        free(child);
        wlr_log(WLR_ERROR, "Could not start the portal capture launcher: %s", strerror(result));
        return;
    }
    server->portal_pid = child->pid;
    wl_list_insert(&server->children, &child->link);
}

static void screenshot_client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, screenshot_client_destroy);
    server->screenshot_client = NULL;
    wl_list_remove(&server->screenshot_client_destroy.link);
}

static bool make_directory_path(char *path) {
    for (char *p = path + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            const int result = mkdir(path, 0755);
            *p = '/';
            if (result < 0 && errno != EEXIST) {
                return false;
            }
        }
    }
    return mkdir(path, 0755) == 0 || errno == EEXIST;
}

// Print key: the helper saves the display under the pointer to
// ~/Pictures/Screenshots/Screenshot_DATE_TIME.png.
static void start_screenshot(struct server *server) {
    const char *home = getenv("HOME");
    if (!server->screenshot_tool || server->screenshot_client || server->locked || !home || *home != '/') {
        return;
    }
    struct wlr_output *target = wlr_output_layout_output_at(server->layout, server->cursor->x, server->cursor->y);
    if (!target) {
        struct output *first;
        wl_list_for_each(first, &server->outputs, link) {
            if (first->handle->enabled) {
                target = first->handle;
                break;
            }
        }
    }
    if (!target) {
        return;
    }
    char directory[PATH_MAX], file[PATH_MAX + 64];
    snprintf(directory, sizeof(directory), "%s/Pictures/Screenshots", home);
    time_t now = time(NULL);
    struct tm local;
    char stamp[32];
    localtime_r(&now, &local);
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &local);
    snprintf(file, sizeof(file), "%s/Screenshot_%s.png", directory, stamp);
    if (!make_directory_path(directory)) {
        wlr_log(WLR_ERROR, "Cannot create %s", directory);
        return;
    }
    struct child_process *child = calloc(1, sizeof(*child));
    int connection[2];
    if (!child || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, connection) < 0) {
        free(child);
        return;
    }
    server->screenshot_client = attach_private_client(server->display, connection[0], "--screenshot-tool");
    if (!server->screenshot_client) {
        close(connection[1]);
        free(child);
        return;
    }
    server->screenshot_client_destroy.notify = screenshot_client_destroyed;
    wl_client_add_destroy_listener(server->screenshot_client, &server->screenshot_client_destroy);
    char *command[] = {(char *)server->screenshot_tool, target->name, file, NULL};
    const int result = spawn_session_client(&child->pid, command, NULL, NULL, connection[0], connection[1], true);
    close(connection[1]);
    if (result) {
        wl_client_destroy(server->screenshot_client);
        free(child);
        wlr_log(WLR_ERROR, "Could not start the screenshot tool: %s", strerror(result));
        return;
    }
    wl_list_insert(&server->children, &child->link);
}

static void settings_client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, settings_client_destroy);
    server->settings_client = NULL;
    wl_list_remove(&server->settings_client_destroy.link);
}

// Opens Lavender Settings. The first window runs on a private connection that
// is allowed to read and change the displays (see output_management_tier_of).
// While it is open, later requests only raise it through the application's own
// single-instance service. The program path is fixed at start-up and the page
// has been checked to be a plain module name.
static void open_settings_page(struct server *server, const char *page) {
    if (!server->settings_app || server->locked) {
        return;
    }
    struct child_process *child = calloc(1, sizeof(*child));
    if (!child) {
        return;
    }
    char *command[] = {(char *)server->settings_app, (char *)(page && *page ? page : NULL), NULL};
    int connection[2] = {-1, -1};
    int result;
    if (server->settings_client) {
        result = spawn_session_client(&child->pid, command, server->display_socket, NULL, -1, -1, false);
    } else {
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, connection) < 0) {
            free(child);
            return;
        }
        server->settings_client = attach_private_client(server->display, connection[0], "--settings-app");
        if (!server->settings_client) {
            close(connection[0]);
            close(connection[1]);
            free(child);
            return;
        }
        server->settings_client_destroy.notify = settings_client_destroyed;
        wl_client_add_destroy_listener(server->settings_client, &server->settings_client_destroy);
        result = spawn_session_client(&child->pid, command, NULL, NULL, connection[0], connection[1], true);
        close(connection[1]);
        if (result) {
            wl_client_destroy(server->settings_client);
        }
    }
    if (result) {
        free(child);
        wlr_log(WLR_ERROR, "Could not start Lavender Settings: %s", strerror(result));
        return;
    }
    wl_list_insert(&server->children, &child->link);
}

// ------------------------------------------------- on-screen keyboard
// KWin starts the keyboard named in kwinrc [Wayland] InputMethod on a private
// connection; so does Carabiner, after input_method_launch.c has checked that
// the system installed it (tracker #1018, 3.4).

static struct wl_client *input_method_authorized_client(void *data) {
    const struct server *server = data;
    return server->input_method_client;
}

static void input_method_client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, input_method_client_destroy);
    wl_list_remove(&server->input_method_client_destroy.link);
    server->input_method_client = NULL;
}

static void stop_input_method(struct server *server) {
    if (server->input_method_pid > 0) {
        // The child entry stays listed and is reaped as an ordinary exit.
        kill(-server->input_method_pid, SIGTERM);
    }
    server->input_method_pid = 0;
    if (server->input_method_client) {
        wl_client_destroy(server->input_method_client);
    }
}

static void configured_input_method(char *out, size_t size) {
    char path[PATH_MAX];
    out[0] = '\0';
    if (!kconfig_config_path("kwinrc", path, sizeof(path))
            || !kconfig_file_value(path, "Wayland", "InputMethod", out, size)) {
        out[0] = '\0';
    }
}

static void start_input_method(struct server *server) {
    stop_input_method(server);
    if (!server->input_method) {
        return;
    }
    char configured[PATH_MAX];
    configured_input_method(configured, sizeof(configured));
    snprintf(server->input_method_desktop, sizeof(server->input_method_desktop), "%s", configured);
    if (!configured[0]) {
        return;
    }
    const char *data_dirs = getenv("XDG_DATA_DIRS");
    if (!data_dirs || !*data_dirs) {
        data_dirs = "/usr/local/share:/usr/share";
    }
    struct input_method_command command;
    char why[160];
    if (!input_method_choose(configured, data_dirs, "/usr/local/bin:/usr/bin", "/usr/", 0, &command, why,
            sizeof(why))) {
        wlr_log(WLR_ERROR, "Not starting the on-screen keyboard %s: %s", configured, why);
        return;
    }
    struct child_process *child = calloc(1, sizeof(*child));
    int connection[2];
    if (!child || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, connection) < 0) {
        free(child);
        wlr_log(WLR_ERROR, "Could not open the on-screen keyboard's connection");
        return;
    }
    server->input_method_client = attach_private_client(server->display, connection[0], "The on-screen keyboard");
    if (!server->input_method_client) {
        close(connection[1]);
        free(child);
        return;
    }
    server->input_method_client_destroy.notify = input_method_client_destroyed;
    wl_client_add_destroy_listener(server->input_method_client, &server->input_method_client_destroy);
    // KWin starts it with its process environment, which has XWayland's DISPLAY: fcitx5 and ibus serve X11 apps
    // through XIM (tracker #1017, piece G).
    const int result = spawn_session_client(&child->pid, command.argv, NULL, server->x11_display, connection[0],
        connection[1], true);
    close(connection[1]);
    if (result) {
        wl_client_destroy(server->input_method_client);
        free(child);
        wlr_log(WLR_ERROR, "Could not start the on-screen keyboard %s: %s", command.program, strerror(result));
        return;
    }
    child->input_method = true;
    server->input_method_pid = child->pid;
    wl_list_insert(&server->children, &child->link);
    kwin_virtual_keyboard_dbus_changed(server->kwin_virtual_keyboard);
    wlr_log(WLR_INFO, "Started the on-screen keyboard %s", command.program);
}

// Returns true when the crashed keyboard should be started again.
static bool input_method_exited(struct server *server, pid_t pid, bool crashed) {
    if (server->input_method_pid != pid) {
        return false;   // one Carabiner stopped itself
    }
    server->input_method_pid = 0;
    if (server->input_method_client) {
        wl_client_destroy(server->input_method_client);
    }
    if (!crashed) {
        return false;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const uint64_t now_ms = (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
    if (input_method_restart_after_crash(&server->input_method_restarts, now_ms)) {
        wlr_log(WLR_ERROR, "The on-screen keyboard crashed; starting it again");
        return true;
    }
    wlr_log(WLR_ERROR, "The on-screen keyboard keeps crashing; leaving it stopped");
    return false;
}

static struct wlr_text_input_v3 *input_method_target_input(struct server *server) {
    return server->input_method_target ? server->input_method_target->input : NULL;
}

// KWin's InputMethod::commitString for text-input-v3: clear the preedit, commit, done.
static void input_method_commit_string(void *data, uint32_t serial, const char *text) {
    (void)serial;
    struct wlr_text_input_v3 *input = input_method_target_input(data);
    if (input && text) {
        wlr_text_input_v3_send_preedit_string(input, NULL, 0, 0);
        wlr_text_input_v3_send_commit_string(input, text);
        wlr_text_input_v3_send_done(input);
    }
}

static void input_method_forget_pending(struct server *server) {
    free(server->input_method_pending);
    server->input_method_pending = NULL;
    input_method_preedit_reset(&server->input_method_preedit);
}

// KWin's InputMethod::setPreeditString for text-input-v3: `commit` is kept to commit if the user leaves the
// preedit, the cursor comes from preedit_cursor and preedit_styling (input_method_preedit.c).
static void input_method_preedit_string(void *data, uint32_t serial, const char *text, const char *commit) {
    (void)serial;
    struct server *server = data;
    struct wlr_text_input_v3 *input = input_method_target_input(server);
    if (!input || !text) {
        input_method_preedit_reset(&server->input_method_preedit);
        return;
    }
    free(server->input_method_pending);
    server->input_method_pending = commit && *commit ? strdup(commit) : NULL;
    int32_t begin = 0, end = 0;
    input_method_preedit_take(&server->input_method_preedit, strlen(text), &begin, &end);
    wlr_text_input_v3_send_preedit_string(input, text, begin, end);
    wlr_text_input_v3_send_done(input);
}

static void input_method_preedit_cursor(void *data, int32_t index) {
    struct server *server = data;
    input_method_preedit_set_cursor(&server->input_method_preedit, index);
}

static void input_method_preedit_styling(void *data, uint32_t index, uint32_t length, uint32_t style) {
    struct server *server = data;
    input_method_preedit_style(&server->input_method_preedit, index, length, style);
}

// KWin's InputMethod::commitPendingText: what the input method said to keep goes into the field, then the
// context is reset.
static void input_method_commit_pending(struct server *server) {
    if (!server->input_method_pending || !input_method_v1_active(server->input_method)) return;
    char *text = server->input_method_pending;
    server->input_method_pending = NULL;
    input_method_commit_string(server, 0, text);
    free(text);
    input_method_v1_reset(server->input_method);
}

// Sends the keymap of `keyboard` to the grab if it has not had it (first key, another keyboard, a layout
// switch), with the repeat info and modifiers, as KWin's InputMethod::installKeyboardGrab does.
static void input_method_grab_sync_keymap(struct server *server, struct wlr_keyboard *keyboard) {
    if (!keyboard || !keyboard->keymap || keyboard->keymap_fd < 0) return;
    if (server->input_method_grab_keyboard == keyboard && server->input_method_grab_keymap == keyboard->keymap) return;
    server->input_method_grab_keyboard = keyboard;
    server->input_method_grab_keymap = keyboard->keymap;
    input_method_v1_grab_keymap(server->input_method, keyboard->keymap_fd, (uint32_t)keyboard->keymap_size);
    input_method_v1_grab_repeat_info(server->input_method, keyboard->repeat_info.rate, keyboard->repeat_info.delay);
    input_method_v1_grab_modifiers(server->input_method, wl_display_next_serial(server->display),
        keyboard->modifiers.depressed, keyboard->modifiers.latched, keyboard->modifiers.locked,
        keyboard->modifiers.group);
}

static void input_method_keyboard_grabbed(void *data) {
    struct server *server = data;
    server->input_method_grab_keyboard = NULL;
    server->input_method_grab_keymap = NULL;
    input_method_grab_sync_keymap(server, wlr_seat_get_keyboard(server->seat));
}

// KWin's InputEventFilter::passToInputMethod: while the input method holds the keyboard, the key goes to it
// instead of the window; otherwise a kept preedit is committed first. Never while locked (there is no context
// then either).
static bool input_method_take_key(struct server *server, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    if (server->locked || !server->input_method) return false;
    if (input_method_v1_grabbing(server->input_method)) {
        input_method_grab_sync_keymap(server, keyboard);
        input_method_v1_grab_key(server->input_method, wl_display_next_serial(server->display), event->time_msec,
            event->keycode, event->state);
        return true;
    }
    input_method_commit_pending(server);
    return false;
}

// KWin's InputMethod::forwardModifiers: the grab follows the keyboard's modifiers.
static void input_method_grab_modifiers(struct server *server, struct wlr_keyboard *keyboard) {
    if (server->locked || !input_method_v1_grabbing(server->input_method)) return;
    input_method_grab_sync_keymap(server, keyboard);
    input_method_v1_grab_modifiers(server->input_method, wl_display_next_serial(server->display),
        keyboard->modifiers.depressed, keyboard->modifiers.latched, keyboard->modifiers.locked,
        keyboard->modifiers.group);
}

// KWin's InputMethod::key: a key the input method did not use goes to the focused window.
static void input_method_key(void *data, uint32_t serial, uint32_t time, uint32_t key, uint32_t state) {
    (void)serial;
    struct server *server = data;
    if (server->locked || !server->input_method_target) return;
    wlr_seat_keyboard_notify_key(server->seat, time, key, state);
}

// KWin's InputMethod::modifiers: the focused window gets the modifiers the input method sets.
static void input_method_modifiers(void *data, uint32_t serial, uint32_t depressed, uint32_t latched,
        uint32_t locked, uint32_t group) {
    (void)serial;
    struct server *server = data;
    if (server->locked || !server->input_method_target) return;
    struct wlr_keyboard_modifiers modifiers = {
        .depressed = depressed, .latched = latched, .locked = locked, .group = group,
    };
    wlr_seat_keyboard_notify_modifiers(server->seat, &modifiers);
}

// KWin's InputMethodEventFilter: a click or touch inside the window being typed into commits a kept preedit.
static void input_method_press(struct server *server, struct wlr_surface *surface) {
    if (!surface || !server->input_method_pending || !server->input_method_target) return;
    struct wlr_surface *focused = server->input_method_target->input->focused_surface;
    if (focused && wlr_surface_get_root_surface(focused) == wlr_surface_get_root_surface(surface)) {
        input_method_commit_pending(server);
    }
}

static void input_method_delete_surrounding(void *data, int32_t index, uint32_t length) {
    struct wlr_text_input_v3 *input = input_method_target_input(data);
    if (!input) {
        return;
    }
    // input-method v1 counts from the cursor (negative is before it); v3 wants
    // byte counts before and after the cursor.
    const uint32_t before = index < 0 ? (uint32_t)-(int64_t)index : 0;
    const uint32_t after = index < 0 ? (length > before ? length - before : 0) : (uint32_t)index + length;
    wlr_text_input_v3_send_delete_surrounding_text(input, before, after);
    wlr_text_input_v3_send_done(input);
}

static void input_method_keysym(void *data, uint32_t serial, uint32_t time, uint32_t sym, uint32_t state,
        uint32_t modifiers) {
    (void)serial;
    (void)modifiers;
    struct server *server = data;
    struct wlr_text_input_v3 *input = input_method_target_input(server);
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
    if (!input || !keyboard || !keyboard->keymap
            || server->seat->keyboard_state.focused_surface != input->focused_surface) {
        return;
    }
    // A key the focused window receives as typed (Backspace, Enter, arrows).
    for (xkb_keycode_t code = xkb_keymap_min_keycode(keyboard->keymap);
            code <= xkb_keymap_max_keycode(keyboard->keymap); code++) {
        const xkb_keysym_t *symbols = NULL;
        const int count = xkb_keymap_key_get_syms_by_level(keyboard->keymap, code, 0, 0, &symbols);
        for (int i = 0; i < count; i++) {
            if (symbols[i] == sym) {
                wlr_seat_keyboard_notify_key(server->seat, time, code - 8,
                    state == WL_KEYBOARD_KEY_STATE_PRESSED ? WL_KEYBOARD_KEY_STATE_PRESSED
                        : WL_KEYBOARD_KEY_STATE_RELEASED);
                return;
            }
        }
    }
}

static void input_method_context_closed(void *data) {
    struct server *server = data;
    input_method_forget_pending(server);
    server->input_method_target = NULL;
    server->input_panel_wanted = false;
    update_input_panel(server);
}

// kwinrc [Wayland] VirtualKeyboardMode (KWin's VirtualKeyboardVisibility), with
// the older VirtualKeyboardEnabled key as KWin reads it.
static int input_panel_mode_setting(void) {
    char path[PATH_MAX], value[16];
    int mode = INPUT_PANEL_SHOW_NON_MOUSE;
    if (kconfig_config_path("kwinrc", path, sizeof(path))) {
        if (kconfig_file_value(path, "Wayland", "VirtualKeyboardMode", value, sizeof(value))) {
            mode = atoi(value);
        } else if (kconfig_file_value(path, "Wayland", "VirtualKeyboardEnabled", value, sizeof(value))) {
            mode = strcmp(value, "false") == 0 ? INPUT_PANEL_SHOW_NEVER : INPUT_PANEL_SHOW_NON_MOUSE;
        }
    }
    return mode >= INPUT_PANEL_SHOW_NEVER && mode <= INPUT_PANEL_SHOW_ANY ? mode : INPUT_PANEL_SHOW_NON_MOUSE;
}

// KWin's rule (inputmethod.cpp shouldShowOnActive): by default the keyboard
// shows when the text field was reached by touch or pen, never after keyboard
// or mouse input.
static bool input_panel_should_show(struct server *server) {
    switch (input_panel_mode_setting()) {
    case INPUT_PANEL_SHOW_NEVER: return false;
    case INPUT_PANEL_SHOW_ANY: return true;
    default: return server->last_input_touch;
    }
}

// kwinrc [Windows] OverlayVirtualKeyboardOnWindows (kwin.kcfg): the keyboard covers windows
// instead of moving them.
static bool keyboard_overlays_windows(void) {
    char path[PATH_MAX], value[16];
    return kconfig_config_path("kwinrc", path, sizeof(path))
        && kconfig_file_value(path, "Windows", "OverlayVirtualKeyboardOnWindows", value, sizeof(value))
        && strcmp(value, "true") == 0;
}

static struct keyboard_avoid_box avoid_box(struct wlr_box box) {
    return (struct keyboard_avoid_box){box.x, box.y, box.width, box.height};
}

static void set_keyboard_window_box(struct window *window, struct wlr_box box) {
    const struct wlr_box current = window_layout_box(window);
    const struct wlr_box applied = window->keyboard_applied;
    if ((current.x == box.x && current.y == box.y && current.width == box.width && current.height == box.height)
            || (applied.x == box.x && applied.y == box.y && applied.width == box.width && applied.height == box.height)) {
        return;
    }
    window->keyboard_applied = box;
    if (window->maximized || window->tile_mode) {
        window->configured_area = box;   // the next work area change puts it back
    }
    position_window(window, box.x, box.y);
    window->ops->request_size(window, box.width, box.height);
}

// Window::setVirtualKeyboardGeometry with an empty keyboard: the saved box
// comes back (the work area for a maximized window, which update_window_area sets).
static void release_keyboard_window(struct server *server) {
    struct window *window = server->keyboard_window;
    server->keyboard_window = NULL;
    if (!window) {
        return;
    }
    const struct wlr_box restore = window->keyboard_restore;
    window->keyboard_restore = window->keyboard_applied = (struct wlr_box){0};
    if (restore.width <= 0 || restore.height <= 0 || window->fullscreen) {
        return;
    }
    if (window->maximized || window->tile_mode) {
        window->configured_area = (struct wlr_box){0};
        update_window_area(window);
        return;
    }
    const struct wlr_box current = window_layout_box(window);
    if (current.x != restore.x || current.y != restore.y
            || current.width != restore.width || current.height != restore.height) {
        position_window(window, restore.x, restore.y);
        window->ops->request_size(window, restore.width, restore.height);
    }
}

// InputMethod::updateInputPanelState: the window with the text field gets out
// of the way of a bottom keyboard, as keyboard_avoid.c says.
static void avoid_keyboard(struct server *server, struct window *window, struct output *output,
        struct wlr_box keyboard) {
    if (server->keyboard_window != window) {
        release_keyboard_window(server);
    }
    if (!window) {
        return;
    }
    if (server->keyboard_window != window) {
        server->keyboard_window = window;
        window->keyboard_restore = window_layout_box(window);
        window->keyboard_applied = (struct wlr_box){0};
    }
    if (window->fullscreen || keyboard_overlays_windows()) {
        return;
    }
    struct wlr_box area = output->usable;
    if (area.width <= 0 || area.height <= 0) {
        return;
    }
    struct keyboard_avoid_box target;
    if (keyboard_avoid_geometry(avoid_box(window->keyboard_restore), avoid_box(keyboard), avoid_box(area),
            window->maximized, &target)) {
        set_keyboard_window_box(window, (struct wlr_box){target.x, target.y, target.width, target.height});
    }
}

struct surface_origin_search {
    const struct wlr_surface *surface;
    bool found;
    double x, y;
};

static void find_surface_origin(struct wlr_scene_buffer *buffer, int sx, int sy, void *data) {
    (void)sx;
    (void)sy;
    struct surface_origin_search *search = data;
    struct wlr_scene_surface *scene_surface = search->found ? NULL : wlr_scene_surface_try_from_buffer(buffer);
    int node_x, node_y;
    if (!scene_surface || scene_surface->surface != search->surface
            || !wlr_scene_node_coords(&buffer->node, &node_x, &node_y)) {
        return;
    }
    // A clipped surface is drawn from an offset into its buffer; take it off to
    // get where the surface's own (0, 0) is.
    double offset_x = 0, offset_y = 0;
    if (buffer->src_box.width > 0 && buffer->src_box.height > 0 && buffer->dst_width > 0 && buffer->dst_height > 0) {
        offset_x = buffer->src_box.x * buffer->dst_width / buffer->src_box.width;
        offset_y = buffer->src_box.y * buffer->dst_height / buffer->src_box.height;
    }
    search->found = true;
    search->x = node_x - offset_x;
    search->y = node_y - offset_y;
}

// Where a client surface's (0, 0) is in layout coordinates, if it is on screen.
static bool surface_layout_origin(struct server *server, const struct wlr_surface *surface, double *x, double *y) {
    struct surface_origin_search search = {.surface = surface};
    for (int layer = 0; layer < SCENE_LAYER_COUNT && !search.found; layer++) {
        if (server->layers[layer]) {
            wlr_scene_node_for_each_buffer(&server->layers[layer]->node, find_surface_origin, &search);
        }
    }
    *x = search.x;
    *y = search.y;
    return search.found;
}

// An overlay panel (a candidate list) goes by the text cursor, as KWin's
// InputPanelV1Window::resetPosition places it (input_panel_place.c).
static void place_overlay_panel(struct server *server, struct wlr_surface *surface) {
    const struct wlr_text_input_v3 *input = server->input_method_target->input;
    double origin_x, origin_y;
    if (!input->focused_surface || !surface_layout_origin(server, input->focused_surface, &origin_x, &origin_y)) {
        return;
    }
    const struct wlr_box rect = input->current.cursor_rectangle;
    const struct input_panel_place_box cursor = {(int)origin_x + rect.x, (int)origin_y + rect.y, rect.width, rect.height};
    struct output *output = nearest_output(server, cursor.x, cursor.y + cursor.height, false);
    if (!output) {
        return;
    }
    struct wlr_box area = output->usable;
    if (area.width <= 0 || area.height <= 0) {
        wlr_output_layout_get_box(server->layout, output->handle, &area);
    }
    int x, y;
    input_panel_place_overlay(cursor, (struct input_panel_place_box){area.x, area.y, area.width, area.height},
        surface->current.width, surface->current.height, &x, &y);
    wlr_scene_node_set_position(&server->input_panel_node->node, x, y);
}

// The keyboard window: shown while its text field is active and the show rule
// said yes, never over the lock screen. Placed as KWin places it: its input
// region centred along the bottom of the usable area of the output that holds
// the focused window.
static void update_input_panel(struct server *server) {
    if (!server->input_panel_node) {
        server->input_panel_visible = false;
        kwin_virtual_keyboard_dbus_changed(server->kwin_virtual_keyboard);
        release_keyboard_window(server);
        return;
    }
    struct wlr_surface *surface = server->input_panel_surface;
    const enum input_panel_mode mode = surface ? input_panel_surface_mode(surface) : INPUT_PANEL_NONE;
    // An overlay panel shows whenever the input method is active, as in KWin's
    // InputPanelV1Window::maybeShow; the keyboard itself also needs the show rule.
    const bool visible = surface && surface->mapped && mode != INPUT_PANEL_NONE
        && server->input_method_target && (mode == INPUT_PANEL_OVERLAY || server->input_panel_wanted)
        && !server->locked && !server->sleep_veil;
    wlr_scene_node_set_enabled(&server->input_panel_node->node, visible);
    server->input_panel_visible = visible;
    kwin_virtual_keyboard_dbus_changed(server->kwin_virtual_keyboard);
    if (!visible || input_panel_surface_mode(surface) != INPUT_PANEL_TOPLEVEL) {
        release_keyboard_window(server);
    }
    if (!visible) {
        return;
    }
    if (mode == INPUT_PANEL_OVERLAY) {
        place_overlay_panel(server, surface);
        return;
    }
    struct window *window = keyboard_focused_window(server);
    struct output *output = window
        ? window_output(server, window->tree->node.x, window->tree->node.y)
        : nearest_output(server, server->cursor->x, server->cursor->y, false);
    if (!output) {
        return;
    }
    struct wlr_box full;
    wlr_output_layout_get_box(server->layout, output->handle, &full);
    struct wlr_box area = output->usable;
    if (area.width <= 0 || area.height <= 0) {
        area = full;
    }
    pixman_box32_t extents = *pixman_region32_extents(&surface->input_region);
    if (extents.x2 <= extents.x1 || extents.y2 <= extents.y1) {
        extents = (pixman_box32_t){0, 0, surface->current.width, surface->current.height};
    }
    const int width = extents.x2 - extents.x1, height = extents.y2 - extents.y1;
    const int x = width < area.width ? area.x + (area.width - width) / 2 : full.x + (full.width - width) / 2;
    const int y = area.y + area.height - height;
    wlr_scene_node_set_position(&server->input_panel_node->node, x - extents.x1, y - extents.y1);
    if (input_panel_surface_mode(surface) == INPUT_PANEL_TOPLEVEL) {
        // KWin's panel frame is the input region's bounding box where it was placed.
        avoid_keyboard(server, window, output, (struct wlr_box){x, y, width, height});
    }
}

// org.kde.KWin /VirtualKeyboard: the tray button, the portal and the settings page.
static void virtual_keyboard_dbus_state(void *data, struct kwin_virtual_keyboard_state *state) {
    struct server *server = data;
    state->available = server->input_method_pid > 0;
    state->active = input_method_v1_active(server->input_method);
    state->visible = server->input_panel_visible;
    state->client_supports_text_input = focused_text_input(server) != NULL;
    state->mode = input_panel_mode_setting();
    state->will_show_on_active = state->available && input_panel_should_show(server);
}

static void virtual_keyboard_dbus_set_mode(void *data, int mode) {
    struct server *server = data;
    char path[PATH_MAX], value[8];
    snprintf(value, sizeof(value), "%d", mode);
    if (!kconfig_config_path("kwinrc", path, sizeof(path))
            || !kconfig_file_set_value(path, "Wayland", "VirtualKeyboardMode", value)) {
        wlr_log(WLR_ERROR, "Could not save the on-screen keyboard mode");
    }
    if (mode == INPUT_PANEL_SHOW_NEVER) {
        server->input_panel_wanted = server->input_panel_forced = false;
        update_input_panel(server);
    }
}

static void virtual_keyboard_dbus_set_active(void *data, bool active) {
    struct server *server = data;
    if (!active) {
        server->input_panel_wanted = server->input_panel_forced = false;
        update_input_panel(server);
    }
}

static void virtual_keyboard_dbus_force_activate(void *data) {
    struct server *server = data;
    server->input_panel_forced = true;
    if (server->input_method_target) {
        server->input_panel_wanted = true;
    }
    update_input_panel(server);
}

static void input_panel_mode_set(void *data, struct wlr_surface *surface, enum input_panel_mode mode) {
    (void)mode;
    struct server *server = data;
    if (server->input_panel_surface != surface) {
        if (server->input_panel_node) {
            wlr_scene_node_destroy(&server->input_panel_node->node);
        }
        server->input_panel_surface = surface;
        server->input_panel_node = wlr_scene_subsurface_tree_create(server->input_panel_tree, surface);
        if (!server->input_panel_node) {
            wlr_log(WLR_ERROR, "Could not show the on-screen keyboard");
            server->input_panel_surface = NULL;
            return;
        }
    }
    update_input_panel(server);
}

static void input_panel_committed(void *data, struct wlr_surface *surface) {
    struct server *server = data;
    if (surface == server->input_panel_surface) {
        update_input_panel(server);
    }
}

static void input_panel_removed(void *data, struct wlr_surface *surface) {
    struct server *server = data;
    if (surface != server->input_panel_surface) {
        return;
    }
    if (server->input_panel_node) {
        wlr_scene_node_destroy(&server->input_panel_node->node);
    }
    server->input_panel_node = NULL;
    server->input_panel_surface = NULL;
}

static bool install_screenshot_capture(struct server *server) {
    server->screenshot_source = wlr_ext_output_image_capture_source_manager_v1_create(server->display, 1);
    server->screenshot_copy = wlr_ext_image_copy_capture_manager_v1_create(server->display, 1);
    return server->screenshot_source && server->screenshot_copy;
}

static bool install_session_lock(struct server *server, int fd) {
    server->lock_manager = wlr_session_lock_manager_v1_create(server->display);
    if (!server->lock_manager) {
        return false;
    }
    listen_wayland(&server->lock_manager->events.new_lock, &server->new_lock, new_lock);
    return fd < 0 || attach_lock_client(server, fd);
}

static void panel_client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, panel_client_destroy);
    workspace_server_authorize(server->workspaces, NULL);
    server->panel_client = NULL;
    sync_taskbar_windows(server);
    wl_list_remove(&server->panel_client_destroy.link);
}

static bool attach_panel_client(struct server *server, int fd) {
    server->panel_client = wl_client_create(server->display, fd);
    if (!server->panel_client) {
        close(fd);
        return false;
    }
    workspace_server_authorize(server->workspaces, server->panel_client);
    server->panel_client_destroy.notify = panel_client_destroyed;
    wl_client_add_destroy_listener(server->panel_client, &server->panel_client_destroy);
    sync_taskbar_windows(server);
    return true;
}

struct session_exit_child {
    pid_t pid;
    const char *name;
};

static void finish_session_children(struct session_exit_child *children, size_t count) {
    // Wait for already-signalled children together so adding shares does
    // not multiply the time the next login must wait.
    const struct timespec interval = { .tv_nsec = 25 * 1000 * 1000L };
    for (unsigned attempt = 0; attempt < 50; ++attempt) {
        bool waiting = false;
        for (size_t i = 0; i < count; ++i) {
            pid_t pid = children[i].pid;
            if (pid <= 0) continue;
            pid_t result = waitpid(pid, NULL, WNOHANG);
            if (result == pid || (result < 0 && errno != EINTR)) {
                children[i].pid = 0;
                continue;
            }
            waiting = true;
            if (attempt == 39) {
                wlr_log(WLR_INFO, "%s did not exit after SIGTERM, stopping it", children[i].name);
                kill(pid, SIGKILL);
            }
        }
        if (!waiting) return;
        nanosleep(&interval, NULL);
    }
    for (size_t i = 0; i < count; ++i) {
        if (children[i].pid > 0) {
            wlr_log(WLR_ERROR, "%s did not finish before logout", children[i].name);
        }
    }
}

static int stop(int signal, void *data) {
    (void)signal;
    wl_display_terminate(data);
    return 0;
}

static int integer_setting(const char *name, int fallback, int minimum, int maximum) {
    const char *value = getenv(name);
    if (!value || !*value) {
        return fallback;
    }
    char *end;
    errno = 0;
    long number = strtol(value, &end, 10);
    if (errno || end == value || *end || number < minimum || number > maximum) {
        wlr_log(WLR_ERROR, "Ignoring %s: expected an integer from %d to %d", name, minimum, maximum);
        return fallback;
    }
    return (int)number;
}

// A logout that drops the Wayland connection of a running application makes it abort,
// and the next login then reports a crash for everything that was open. Ask first: every
// window gets a close request, then every client still connected gets SIGTERM, and the
// display keeps being served until they leave or the time runs out.
static size_t connected_clients(struct server *server) {
    return (size_t)wl_list_length(wl_display_get_client_list(server->display));
}

static void serve_until(struct server *server, bool (*done)(struct server *), int milliseconds) {
    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);
    struct wl_event_loop *loop = wl_display_get_event_loop(server->display);
    for (;;) {
        if (done(server)) return;
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long elapsed = (now.tv_sec - start.tv_sec) * 1000L + (now.tv_nsec - start.tv_nsec) / 1000000L;
        if (elapsed >= milliseconds) return;
        wl_display_flush_clients(server->display);
        wl_event_loop_dispatch(loop, 50);
    }
}

static bool no_windows_left(struct server *server) {
    return wl_list_empty(&server->mapped_windows);
}

static bool no_clients_left(struct server *server) {
    return connected_clients(server) == 0;
}

// Logout, before windows are asked to close: every window's place into the store, and the apps to start
// again at the next login into KDE's plasmasessionrestorestaterc (what plasma-fallback-session-save does
// at a KDE logout). KDE's own plasma-fallback-session-restore reads it at login. Shell, panel and
// compartment windows are left out of the app list.
static void save_session_for_logout(struct server *server) {
    const size_t count = (size_t)wl_list_length(&server->mapped_windows);
    char (*ids)[256] = calloc(count + 1, sizeof(*ids));
    const char **list = calloc(count + 1, sizeof(*list));
    size_t used = 0;
    const char *data_home = getenv("XDG_DATA_HOME");
    const char *data_dirs = getenv("XDG_DATA_DIRS");
    struct window *window;
    wl_list_for_each_reverse(window, &server->mapped_windows, mapped_link) {
        struct session_window_state state;
        if (window->handle && capture_session_state(window, &state)) {
            session_management_record(server->session_management, window->handle, &state);
        }
        if (!ids || !list || used >= count || window->compartment_view || !window->ops->get_identity) continue;
        struct wl_client *client = window->surface && window->surface->resource
            ? wl_resource_get_client(window->surface->resource) : NULL;
        if (client && client == server->panel_client) continue;
        const char *app_id = window->ops->get_identity(window).app_id;
        struct launch_app app;
        if (!app_id || !launch_feedback_find_app(app_id, data_home, data_dirs, &app)) continue;
        const int length = snprintf(ids[used], sizeof(*ids), "%s.desktop", app_id);
        if (length <= 0 || (size_t)length >= sizeof(*ids)) continue;
        list[used] = ids[used];
        used++;
    }
    if (ids && list && !session_save_app_list(list, used)) {
        wlr_log(WLR_ERROR, "Could not save the list of apps to start at the next login");
    }
    session_management_flush(server->session_management);
    free(list);
    free(ids);
}

static void close_clients_before_exit(struct server *server) {
    const int window_ms = integer_setting("MYTOP_SESSION_CLOSE_TIMEOUT_MS", 5000, 0, 30000);
    const int client_ms = integer_setting("MYTOP_SESSION_TERM_TIMEOUT_MS", 3000, 0, 30000);
    if (window_ms > 0 && !wl_list_empty(&server->mapped_windows)) {
        struct window *window;
        wl_list_for_each(window, &server->mapped_windows, mapped_link) {
            if (window->ops && window->ops->request_close) window->ops->request_close(window);
        }
        serve_until(server, no_windows_left, window_ms);
        if (!wl_list_empty(&server->mapped_windows)) {
            wlr_log(WLR_INFO, "Some windows did not close before logout");
        }
    }
    if (client_ms > 0) {
        struct wl_client *skip = NULL;
#if WLR_HAS_XWAYLAND
        if (server->xwayland && server->xwayland->server) skip = server->xwayland->server->client;
#endif
        const pid_t self = getpid();
        struct wl_list *clients = wl_display_get_client_list(server->display);
        for (struct wl_list *link = clients->next; link != clients; link = link->next) {
            struct wl_client *client = wl_client_from_link(link);
            pid_t pid = 0;
            uid_t uid;
            gid_t gid;
            wl_client_get_credentials(client, &pid, &uid, &gid);
            if (client == skip || pid <= 1 || pid == self || uid != getuid()) continue;
            kill(pid, SIGTERM);
        }
        serve_until(server, no_clients_left, client_ms);
        if (connected_clients(server) > 0) {
            wlr_log(WLR_INFO, "%zu applications were still connected at logout", connected_clients(server));
        }
    }
}

static bool valid_option_file(const char *name, const char *path, int mode) {
    struct stat metadata;
    if (path[0] == '/' && stat(path, &metadata) == 0 && S_ISREG(metadata.st_mode) && access(path, mode) == 0) {
        return true;
    }
    fprintf(stderr, "%s expects an absolute path to a %s file\n", name, mode == X_OK ? "runnable" : "readable");
    return false;
}

static bool parse_options(struct server *server, int *lock_fd, int argc, char *argv[]) {
    if (argc % 2 != 1) {
        return false;
    }
    bool idle_lock_seen = false;
    for (int i = 1; i < argc; i += 2) {
        const char *name = argv[i];
        const char *value = argv[i + 1];
        if (strcmp(name, "--lock-fd") == 0 && *lock_fd < 0) {
            char *end;
            errno = 0;
            long fd = strtol(value, &end, 10);
            if (errno || end == value || *end != '\0' || fd < 3 || fd > INT_MAX) {
                return false;
            }
            *lock_fd = fd;
        } else if (strcmp(name, "--headless-host-fd") == 0 && !server->hosted_headless) {
            char *end;
            errno = 0;
            long fd = strtol(value, &end, 10);
            if (errno || end == value || *end != '\0' || fd < 3 || fd > INT_MAX) return false;
            server->hosted_headless = true;
            server->headless_host_fd = fd;
        } else if (strcmp(name, "--compartment-view-fd") == 0 &&
                server->compartment_view_count < MAX_COMPARTMENT_VIEWS) {
            char *end;
            errno = 0;
            long fd = strtol(value, &end, 10);
            if (errno || end == value || *end != '\0' || fd < 3 || fd > INT_MAX) return false;
            for (size_t j = 0; j < server->compartment_view_count; j++) {
                if (server->compartment_views[j].fd == fd) return false;
            }
            server->compartment_views[server->compartment_view_count++].fd = fd;
#if defined(MYTOP_HAVE_LOGIND) && WLR_HAS_SESSION
        } else if (strcmp(name, "--direct-logind") == 0 && !server->require_direct_logind && strcmp(value, "on") == 0) {
            server->require_direct_logind = true;
#endif
#if WLR_HAS_XWAYLAND
        } else if (strcmp(name, "--xwayland") == 0 && !server->enable_xwayland) {
            if (strcmp(value, "on") != 0 && strcmp(value, "auto") != 0) {
                return false;
            }
            server->enable_xwayland = true;
            server->require_xwayland = strcmp(value, "on") == 0;
#endif
        } else if (strcmp(name, "--touch-output") == 0 && !server->touch_output) {
            if (!*value) {
                return false;
            }
            server->touch_output = value;
        } else if (strcmp(name, "--output-scale") == 0 && !server->output_scale) {
            char *end;
            errno = 0;
            float scale = strtof(value, &end);
            if (errno || end == value || *end || !(scale >= 1.0f && scale <= 4.0f)) {
                fprintf(stderr, "--output-scale expects a number from 1 to 4\n");
                return false;
            }
            server->output_scale = scale;
        } else if (strcmp(name, "--idle-lock") == 0 && !idle_lock_seen) {
            idle_lock_seen = true;
            char *end;
            errno = 0;
            long seconds = strtol(value, &end, 10);
            if (errno || end == value || *end != '\0' || seconds < 0 || seconds > INT_MAX / 1000) {
                fprintf(stderr, "--idle-lock expects a whole number of seconds from 0 to %d\n", INT_MAX / 1000);
                return false;
            }
            server->idle_lock_delay_ms = (int)seconds * 1000;
        } else if (strcmp(name, "--exit-shortcut") == 0 && !server->exit_shortcut && strcmp(value, "on") == 0) {
            server->exit_shortcut = true;
        } else if (strcmp(name, "--lavender-lock-shortcut") == 0
                && !server->lavender_lock_shortcut && strcmp(value, "on") == 0) {
            server->lavender_lock_shortcut = true;
        } else if (strcmp(name, "--super-launcher-shortcut") == 0
                && !server->super_launcher_shortcut && strcmp(value, "on") == 0) {
            server->super_launcher_shortcut = true;
        } else if (strcmp(name, "--panel-config") == 0 && !server->panel_config) {
            if (!valid_option_file(name, value, R_OK)) {
                return false;
            }
            server->panel_config = value;
        } else if (strcmp(name, "--panel-style") == 0 && !server->panel_style) {
            if (!valid_option_file(name, value, R_OK)) {
                return false;
            }
            server->panel_style = value;
        } else if (!valid_option_file(name, value, X_OK)) {
            return false;
        } else if (strcmp(name, "--locker") == 0 && !server->locker) {
            server->locker = value;
        } else if (strcmp(name, "--terminal") == 0 && !server->terminal) {
            server->terminal = value;
        } else if (!server->launcher &&
                (strcmp(name, "--launcher") == 0 || strcmp(name, "--launcher-output") == 0)) {
            server->launcher = value;
            server->launcher_takes_output = strcmp(name, "--launcher-output") == 0;
        } else if (strcmp(name, "--runner") == 0 && !server->runner) {
            server->runner = value;
        } else if (strcmp(name, "--wpctl") == 0 && !server->wpctl) {
            server->wpctl = value;
        } else if (strcmp(name, "--panel") == 0 && !server->panel) {
            server->panel = value;
            server->panel_requires_config = true;
        } else if (strcmp(name, "--shell-panel") == 0 && !server->panel) {
            server->panel = value;
        } else if (strcmp(name, "--polkit-agent") == 0 && !server->polkit_agent && value[0] == '/') {
            server->polkit_agent = value;
        } else if (strcmp(name, "--notifications") == 0 && !server->notifications) {
            server->notifications = value;
        } else if (strcmp(name, "--capture-client") == 0 &&
                value[0] == '/' && server->share_count < MAX_WINDOW_SHARES) {
            for (size_t share = 0; share < server->share_count; share++) {
                if (strcmp(server->shares[share].command, value) == 0) return false;
            }
            server->shares[server->share_count++].command = value;
        } else if (strcmp(name, "--settings-app") == 0 && !server->settings_app && value[0] == '/') {
            server->settings_app = value;
        } else if (strcmp(name, "--screenshot-tool") == 0 && !server->screenshot_tool) {
            server->screenshot_tool = value;
        } else if (strcmp(name, "--portal-capture-launcher") == 0 && !server->portal_launcher) {
            server->portal_launcher = value;
        } else if (strcmp(name, "--portal-capture-backend") == 0 && !server->portal_backend) {
            server->portal_backend = value;
        } else if (strcmp(name, "--compartment-viewer") == 0 && !server->compartment_viewer) {
            server->compartment_viewer = value;
        } else if (strcmp(name, "--desktop-session") == 0 && !server->desktop_session) {
            server->desktop_session = value;
        } else if (strcmp(name, "--private-desktop-session") == 0 && !server->desktop_session) {
            server->desktop_session = value;
            server->private_desktop_session = true;
        } else if (strcmp(name, "--session-menu") == 0 && !server->session_menu) {
            server->session_menu = value;
        } else if (strcmp(name, "--confirm-exit") == 0 && !server->session_menu) {
            server->session_menu = value;
            server->confirm_session_exit = true;
        } else if (strcmp(name, "--activation-environment") == 0 && !server->activation_environment) {
            server->activation_environment = value;
        } else if (strcmp(name, "--open-home") == 0 && !server->open_home) {
            const char *home = getenv("HOME");
            if (!home || home[0] != '/') {
                return false;
            }
            server->open_home = value;
        } else {
            return false;
        }
    }
    for (size_t i = 0; i < server->compartment_view_count; i++) {
        if (server->compartment_views[i].fd == *lock_fd) return false;
    }
    // This host captures the entire virtual seat, never a native login or a
    // desktop shared through Windowcast. Do not combine their authorities.
    if (server->hosted_headless && (*lock_fd >= 0 || server->locker || server->require_direct_logind
            || server->desktop_session || server->panel || server->portal_launcher || server->screenshot_tool
            || server->settings_app || server->share_count || server->compartment_view_count
            || server->compartment_viewer || server->idle_lock_delay_ms)) return false;
    return (*lock_fd < 0 || !server->locker)
        && (!!server->portal_launcher == !!server->portal_backend)
        && (!server->portal_launcher || *lock_fd >= 0 || server->locker)
        && (!server->idle_lock_delay_ms || server->locker)
        && (!server->private_desktop_session || !server->panel)
        && (!server->exit_shortcut || !server->session_menu)
        && (server->panel_requires_config == !!server->panel_config)
        && (!server->panel_style || server->panel_config);
}

static const char *facade_active_output_name(void *data) {
    struct server *server = data;
    if (!server->cursor || !server->layout) return NULL;
    const struct output *output = nearest_output(server, server->cursor->x, server->cursor->y, false);
    return output && output->handle ? output->handle->name : NULL;
}

static bool facade_tablet_mode_available(void *data) {
    const struct server *server = data;
    return server->form_factor && form_factor_available(server->form_factor);
}

// Night Light. The settings are the `[NightColor]` group of kwinrc, which the
// Night Light settings page writes before it calls org.kde.KWin.reconfigure.
// Colour is applied as a gamma ramp on every output that has one.
static int64_t wall_clock_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int64_t local_ms_of_day(void) {
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    return ((int64_t)local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec) * 1000;
}

static void nightlight_reload(struct server *server) {
    char path[PATH_MAX];
    const char *root = getenv("XDG_CONFIG_HOME");
    if (root && *root == '/') {
        snprintf(path, sizeof(path), "%s/kwinrc", root);
    } else if (getenv("HOME")) {
        snprintf(path, sizeof(path), "%s/.config/kwinrc", getenv("HOME"));
    } else {
        path[0] = '\0';
    }
    char *text = NULL;
    FILE *file = path[0] ? fopen(path, "r") : NULL;
    if (file) {
        text = calloc(1, 65536);
        if (text && fread(text, 1, 65535, file) == 0) {
            text[0] = '\0';
        }
        fclose(file);
    }
    nightlight_parse_config(text, &server->nightlight_config);
    free(text);
}

static int nightlight_target(struct server *server, bool *daylight) {
    if (server->nightlight_preview_k && wall_clock_ms() < server->nightlight_preview_end) {
        *daylight = false;
        return (int)server->nightlight_preview_k;
    }
    server->nightlight_preview_k = 0;
    if (server->nightlight_inhibited) {
        *daylight = true;
        return NIGHTLIGHT_NEUTRAL_K;
    }
    return nightlight_temperature(&server->nightlight_config, &server->nightlight_schedule,
        wall_clock_ms(), local_ms_of_day(), daylight);
}

static void nightlight_apply(struct server *server, bool force) {
    bool daylight;
    const int kelvin = nightlight_target(server, &daylight);
    if (!force && kelvin == server->nightlight_applied_k) {
        kwin_facade_nightlight_changed(server->kwin_facade);
        return;
    }
    if (kelvin == NIGHTLIGHT_NEUTRAL_K && server->nightlight_applied_k == 0) {
        // Never changed anything: leave the outputs' own gamma alone.
        server->nightlight_applied_k = kelvin;
        kwin_facade_nightlight_changed(server->kwin_facade);
        return;
    }
    float white[3];
    nightlight_white_point(kelvin, white);
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        struct wlr_output *handle = output->handle;
        const size_t size = handle->enabled ? wlr_output_get_gamma_size(handle) : 0;
        if (size == 0) {
            continue;
        }
        uint16_t *ramps = calloc(size * 3, sizeof(uint16_t));
        if (!ramps) {
            continue;
        }
        nightlight_fill_ramp(ramps, ramps + size, ramps + 2 * size, size, white);
        struct wlr_output_state state;
        wlr_output_state_init(&state);
        wlr_output_state_set_gamma_lut(&state, size, ramps, ramps + size, ramps + 2 * size);
        if (!wlr_output_commit_state(handle, &state)) {
            wlr_log(WLR_DEBUG, "Could not set the colour temperature on %s", handle->name);
        }
        wlr_output_state_finish(&state);
        free(ramps);
    }
    server->nightlight_applied_k = kelvin;
    kwin_facade_nightlight_changed(server->kwin_facade);
}

static int nightlight_tick(void *data) {
    struct server *server = data;
    nightlight_apply(server, false);
    wl_event_source_timer_update(server->nightlight_timer, 60000);
    return 0;
}

// Power Devil owns battery warnings and the critical action. When it is not
// running, the compositor does the same with Power Devil's own settings; when
// it is running, the compositor only steps in just below the critical level if
// nothing happened. A laptop that runs flat without a warning can lose its battery.
#define POWER_DEVIL_SERVICE "org.kde.Solid.PowerManagement"

static void run_power_command(struct server *server, char *const command[]) {
    struct child_process *child = calloc(1, sizeof(*child));
    if (!child) return;
    const int result = spawn_session_client(&child->pid, command, server->display_socket, NULL, -1, -1, false);
    if (result) {
        free(child);
        wlr_log(WLR_ERROR, "Could not run %s: %s", command[0], strerror(result));
        return;
    }
    wl_list_insert(&server->children, &child->link);
}

static bool file_contains(const char *path, const char *needle) {
    char text[256] = "";
    FILE *file = fopen(path, "r");
    if (!file) return false;
    const size_t n = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[n] = '\0';
    return strstr(text, needle) != NULL;
}

// Needs a resume device, hibernation in the kernel and no lockdown.
static bool can_hibernate(void) {
    char resume[64] = "";
    FILE *file = fopen("/sys/power/resume", "r");
    if (!file) return false;
    if (!fgets(resume, sizeof(resume), file)) resume[0] = '\0';
    fclose(file);
    return file_contains("/sys/power/state", "disk") && resume[0] != '\0' && strncmp(resume, "0:0", 3) != 0
        && !file_contains("/sys/kernel/security/lockdown", "[integrity]")
        && !file_contains("/sys/kernel/security/lockdown", "[confidentiality]");
}

static void battery_guard_notify(struct server *server, bool critical, int percent) {
    char body[160];
    snprintf(body, sizeof(body), critical
        ? "Battery at %d%%. The computer will go to sleep soon. Plug in the charger now."
        : "Battery at %d%%. Plug in the charger.", percent);
    char *command[] = {"/usr/bin/notify-send", "-u", "critical", "-i",
        critical ? "battery-caution" : "battery-low", critical ? "Battery critical" : "Battery low", body, NULL};
    run_power_command(server, command);
}

static void battery_guard_act(struct server *server, int configured) {
    int action = configured;
    if (action == BATTERY_ACTION_AUTO) {
        action = can_hibernate() ? BATTERY_ACTION_HIBERNATE : BATTERY_ACTION_SLEEP;
    }
    if (action == BATTERY_ACTION_HIBERNATE) {
        // Fall back to sleep when the machine cannot hibernate after all.
        char *command[] = {"/bin/sh", "-c", "systemctl hibernate || systemctl suspend", NULL};
        run_power_command(server, command);
    } else if (action == BATTERY_ACTION_SLEEP) {
        char *command[] = {"/usr/bin/systemctl", "suspend", NULL};
        run_power_command(server, command);
    } else if (action == BATTERY_ACTION_SHUTDOWN) {
        char *command[] = {"/usr/bin/systemctl", "poweroff", NULL};
        run_power_command(server, command);
    }
}

static int battery_tick(void *data) {
    struct server *server = data;
    int next_ms = 30000;
    const bool power_devil = kwin_facade_name_has_owner(server->kwin_facade, POWER_DEVIL_SERVICE);
    struct battery_guard_config config;
    battery_guard_default_config(&config);
    const char *base = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    char path[PATH_MAX];
    path[0] = '\0';
    if (base && *base == '/') {
        snprintf(path, sizeof(path), "%s/powerdevilrc", base);
    } else if (home && *home == '/') {
        snprintf(path, sizeof(path), "%s/.config/powerdevilrc", home);
    }
    FILE *file = path[0] ? fopen(path, "r") : NULL;
    if (file) {
        char text[8192];
        const size_t n = fread(text, 1, sizeof(text) - 1, file);
        fclose(file);
        text[n] = '\0';
        battery_guard_parse_config(text, &config);
    }
    if (power_devil) {
        // Power Devil is responsible. This is only a backstop in case its own
        // critical action did not happen (for example hibernation is refused):
        // act a little below its critical level.
        const int backstop = config.critical_level > 4 ? config.critical_level - 2 : 2;
        config.low_level = config.critical_level = backstop;
    }
    const struct battery_reading reading = battery_guard_read("/sys/class/power_supply");
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    switch (battery_guard_step(&server->battery_state, &config, reading, now.tv_sec)) {
    case BATTERY_EVENT_LOW:
        wlr_log(WLR_INFO, "Battery low (%d%%)%s", reading.percent, power_devil ? "" : "; Power Devil is not running");
        battery_guard_notify(server, false, reading.percent);
        break;
    case BATTERY_EVENT_CRITICAL:
        wlr_log(WLR_INFO, "Battery critical (%d%%)%s", reading.percent, power_devil ? "" : "; Power Devil is not running");
        battery_guard_notify(server, true, reading.percent);
        break;
    case BATTERY_EVENT_ACT:
        wlr_log(WLR_INFO, "Battery critical (%d%%): acting%s", reading.percent, power_devil ? " as a backstop for Power Devil" : "; Power Devil is not running");
        battery_guard_act(server, config.action);
        break;
    case BATTERY_EVENT_NONE:
        break;
    }
    if (reading.present && reading.discharging && reading.percent <= config.low_level) {
        next_ms = 10000;
    }
    wl_event_source_timer_update(server->battery_timer, next_ms);
    return 0;
}

static void facade_nightlight_status(void *data, struct kwin_facade_nightlight *status) {
    struct server *server = data;
    bool daylight;
    const int target = nightlight_target(server, &daylight);
    status->available = true;
    status->enabled = server->nightlight_config.active;
    status->running = server->nightlight_config.active && !server->nightlight_inhibited
        && target != NIGHTLIGHT_NEUTRAL_K;
    status->inhibited = server->nightlight_inhibited;
    status->daylight = daylight;
    status->current_k = server->nightlight_applied_k ? (uint32_t)server->nightlight_applied_k : NIGHTLIGHT_NEUTRAL_K;
    status->target_k = (uint32_t)target;
    status->mode = (uint32_t)server->nightlight_config.mode;
}

static void facade_nightlight_inhibit_changed(void *data, bool inhibited) {
    struct server *server = data;
    server->nightlight_inhibited = inhibited;
    nightlight_apply(server, false);
}

static void facade_nightlight_preview(void *data, uint32_t kelvin) {
    struct server *server = data;
    server->nightlight_preview_k = kelvin >= NIGHTLIGHT_MIN_K && kelvin <= NIGHTLIGHT_MAX_K ? kelvin : 0;
    server->nightlight_preview_end = wall_clock_ms() + 15000;
    nightlight_apply(server, false);
}

static void facade_open_settings(void *data, const char *page) {
    open_settings_page(data, page);
}

// Guarded shortcut calls: blockGlobalShortcuts(true) silences every hotkey, the lock key included, and
// setForeignShortcut changes a shortcut that belongs to another program. A program that owns a window may block
// (a shortcut editor, a remote desktop); the settings program the compositor started may change foreign shortcuts.
// Anyone else is decided by the rules, and the person is asked when they have no answer yet.
struct accel_question {
    kglobalaccel_answer_fn answer;
    void *pending;
};

static void accel_question_done(void *token, bool allowed) {
    struct accel_question *question = token;
    question->answer(question->pending, allowed);
    free(question);
}

static bool caller_is_settings_program(const struct server *server, const struct caller_identity *caller) {
    if (server->locked || !server->settings_client) return false;
    pid_t pid = 0;
    wl_client_get_credentials(server->settings_client, &pid, NULL, NULL);
    return pid > 0 && pid == caller->pid;
}

static bool caller_owns_window(struct server *server, const struct caller_identity *caller) {
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        pid_t pid = 0;
        wl_client_get_credentials(wl_resource_get_client(window->handle->resource), &pid, NULL, NULL);
        if (pid == caller->pid) return true;
    }
    return false;
}

static enum kglobalaccel_access accel_access(void *data, const struct caller_identity *caller,
        enum kglobalaccel_guarded what, const char *detail, kglobalaccel_answer_fn answer, void *pending) {
    struct server *server = data;
    if (!caller_identity_is_trustworthy(caller, (uint32_t)geteuid())) return KGLOBALACCEL_DENY;
    const enum caller_call call = what == KGLOBALACCEL_GUARD_BLOCK ? CALL_BLOCK_SHORTCUTS : CALL_SHORTCUT_FOREIGN;
    if (call == CALL_BLOCK_SHORTCUTS && caller_owns_window(server, caller)) return KGLOBALACCEL_ALLOW;
    if (call == CALL_SHORTCUT_FOREIGN && caller_is_settings_program(server, caller)) return KGLOBALACCEL_ALLOW;
    switch (caller_rules_decide(server->caller_rules, caller, call)) {
    case VERDICT_ALLOW: return KGLOBALACCEL_ALLOW;
    case VERDICT_DENY:
    case VERDICT_SILENT_DENY: return KGLOBALACCEL_DENY;
    case VERDICT_ASK: break;
    }
    if (server->locked || !server->prompt) return KGLOBALACCEL_DENY;
    struct accel_question *question = calloc(1, sizeof(*question));
    if (!question) return KGLOBALACCEL_DENY;
    question->answer = answer;
    question->pending = pending;
    struct prompt_request request = {.caller = *caller, .call = call, .done = accel_question_done, .token = question};
    snprintf(request.detail, sizeof(request.detail), "%s", detail ? detail : "");
    prompt_ask(server, &request);
    return KGLOBALACCEL_ASK;
}

// getWindowInfo and queryWindowInfo for KDE's Window Rules page (kwin_window_info.h): only the settings program
// the compositor started may ask, and a queried window is the one the person clicks next.
static void fill_window_info(struct window *window, struct kwin_window_info_data *out) {
    memset(out, 0, sizeof(*out));
    const struct window_identity identity = window->ops->get_identity(window);
    const struct wlr_box box = window_layout_box(window);
    snprintf(out->uuid, sizeof(out->uuid), "%s", window->uuid);
    snprintf(out->resource_class, sizeof(out->resource_class), "%s", identity.app_id ? identity.app_id : "");
    snprintf(out->resource_name, sizeof(out->resource_name), "%s", identity.app_id ? identity.app_id : "");
    snprintf(out->desktop_file, sizeof(out->desktop_file), "%s", identity.app_id ? identity.app_id : "");
    snprintf(out->caption, sizeof(out->caption), "%s", identity.title ? identity.title : "");
    out->has_transient_parent = window->handle && window->handle->parent;
    out->type = out->has_transient_parent ? 5 : 0; // KWin's WindowType: Dialog, Normal
    out->x = box.x;
    out->y = box.y;
    out->width = box.width;
    out->height = box.height;
    out->minimized = window->minimized;
    out->fullscreen = window->fullscreen;
    out->keep_above = window->keep_above;
    out->keep_below = window->keep_below;
    out->skip_taskbar = window->skip_taskbar;
    out->maximize_horizontal = out->maximize_vertical = window->maximized;
    const unsigned desktop_count = virtual_desktops_count(window->server->desktops);
    for (unsigned i = 0; i < desktop_count && out->desktop_count < 25; i++) {
        const char *id = virtual_desktops_id(window->server->desktops, i);
        if (id && window_desktops_lists(window->desktops, i)) {
            snprintf(out->desktops[out->desktop_count++], sizeof(out->desktops[0]), "%s", id);
        }
    }
    if (window->surface && window->surface->resource) {
        pid_t pid = 0;
        wl_client_get_credentials(wl_resource_get_client(window->surface->resource), &pid, NULL, NULL);
        out->pid = (int)pid;
    }
}

static bool facade_displays_authorized(void *data, int pid);

static bool window_info_sender_allowed(void *data, void *message) {
#ifdef MYTOP_HAVE_LOGIND
    struct caller_identity caller;
    if (!caller_identity_from_message(message, &caller)
            || !caller_identity_is_trustworthy(&caller, (uint32_t)geteuid())) {
        return false;
    }
    return facade_displays_authorized(data, (int)caller.pid);
#else
    (void)data;
    (void)message;
    return false;
#endif
}

static bool window_info_lookup(void *data, const char *uuid, struct kwin_window_info_data *out) {
    struct server *server = data;
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window->uuid[0] && !strcmp(window->uuid, uuid) && window->surface->mapped) {
            fill_window_info(window, out);
            return true;
        }
    }
    return false;
}

static bool window_info_start_pick(void *data) {
    struct server *server = data;
    if (server->locked || prompt_up(server)) return false;
    if (server->window_menu_open) window_menu_hide(server);
    server->picking_window = true;
    wlr_seat_pointer_notify_clear_focus(server->seat);
    wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "crosshair");
    return true;
}

static void finish_window_pick(struct server *server, bool pick) {
    server->picking_window = false;
    struct window *window = NULL;
    if (pick && !server->locked) {
        struct wlr_surface *surface = NULL;
        double sx, sy;
        struct focus_target *target = pointer_target(server, &surface, &sx, &sy);
        window = target ? target->window : NULL;
        if (window && (!window->surface->mapped || !window->uuid[0])) window = NULL;
    }
    if (window) {
        struct kwin_window_info_data data;
        fill_window_info(window, &data);
        kwin_window_info_pick_finished(server->kwin_window_info, &data);
    } else {
        kwin_window_info_pick_finished(server->kwin_window_info, NULL);
    }
    wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
}

static void attach_window_info(struct server *server, void *bus) {
    if (server->picking_window) finish_window_pick(server, false);
    kwin_window_info_destroy(server->kwin_window_info);
    server->kwin_window_info = NULL;
    if (bus) {
        const struct kwin_window_info_callbacks callbacks = {
            .data = server,
            .sender_allowed = window_info_sender_allowed,
            .lookup = window_info_lookup,
            .start_pick = window_info_start_pick,
        };
        server->kwin_window_info = kwin_window_info_create(bus, &callbacks);
    }
}

// The KWin input device objects (kwin_input_devices.h) live on the facade's bus.
static const char *renderer_name(struct wlr_renderer *renderer) {
    // Carabiner renders with GLES2 or, without a GPU, pixman; a Vulkan renderer would also be reported as "gles".
    if (renderer && wlr_renderer_is_pixman(renderer)) return "pixman";
    return "gles2";
}

// The Cursors settings page wrote kcminputrc and sent KGlobalSettings CursorChanged (piece K, K24).
static void cursor_theme_changed(void *data) {
    struct server *server = data;
    char *kcminputrc = read_config_text("kcminputrc");
    struct cursor_theme_choice choice;
    cursor_theme_from_kcminputrc(kcminputrc, &choice);
    free(kcminputrc);
#if WLR_HAS_XWAYLAND
    struct wlr_xwayland *xwayland = server->xwayland;
#else
    struct wlr_xwayland *xwayland = NULL;
#endif
    cursor_theme_apply(server->cursor, &server->cursor_theme, &server->cursor_choice, &choice, xwayland);
}

static void facade_bus_attached(void *data, void *bus) {
    struct server *server = data;
    cursor_theme_unwatch(server->cursor_theme_watch);
    server->cursor_theme_watch = bus ? cursor_theme_watch(bus, cursor_theme_changed, server) : NULL;
    xwayland_settings_unwatch(server->xwayland_settings_watch);
    server->xwayland_settings_watch = bus ? xwayland_settings_watch(bus, xwayland_settings_reload, server) : NULL;
    attach_window_info(server, bus);
    kwin_virtual_keyboard_dbus_destroy(server->kwin_virtual_keyboard);
    server->kwin_virtual_keyboard = NULL;
    if (bus) {
        const struct kwin_virtual_keyboard_callbacks keyboard_callbacks = {
            .data = server,
            .state = virtual_keyboard_dbus_state,
            .set_mode = virtual_keyboard_dbus_set_mode,
            .set_active = virtual_keyboard_dbus_set_active,
            .force_activate = virtual_keyboard_dbus_force_activate,
        };
        server->kwin_virtual_keyboard = kwin_virtual_keyboard_dbus_create(bus, &keyboard_callbacks);
    }
    kwin_input_devices_attach_bus(server->input_devices, bus);
    // Piece H's objects live exactly as long as the facade's bus.
    kwin_effects_dbus_destroy(server->kwin_effects);
    kwin_compositor_dbus_destroy(server->kwin_compositor);
    kwin_session_dbus_destroy(server->kwin_session);
    server->kwin_effects = NULL;
    server->kwin_compositor = NULL;
    server->kwin_session = NULL;
    if (bus) {
        server->kwin_effects = kwin_effects_dbus_create(bus);
        server->kwin_compositor = kwin_compositor_dbus_create(bus, renderer_name(server->renderer));
        server->kwin_session = kwin_session_dbus_create(bus);
    }
}

// org.kde.kwin.Effects answers from piece F's effects (effects.h, effects_scene.h).
static size_t effects_provider_list(void *data, const char **names, size_t max) {
    (void)data;
    return effects_list(names, max);
}

static bool effects_provider_is_loaded(void *data, const char *name) {
    const struct server *server = data;
    enum effect_id id;
    return server->effects && effects_id_from_name(name, &id) && effects_scene_is_loaded(server->effects, id);
}

static bool effects_provider_load(void *data, const char *name) {
    struct server *server = data;
    enum effect_id id;
    if (!server->effects || !effects_id_from_name(name, &id)) return false;
    effects_scene_set_loaded(server->effects, id, true);
    kwin_effects_dbus_changed();
    return effects_scene_is_loaded(server->effects, id);
}

static void effects_provider_unload(void *data, const char *name) {
    struct server *server = data;
    enum effect_id id;
    if (!server->effects || !effects_id_from_name(name, &id)) return;
    effects_scene_set_loaded(server->effects, id, false);
    kwin_effects_dbus_changed();
}

static void effects_provider_reconfigure(void *data, const char *name) {
    (void)name;
    struct server *server = data;
    // KWin re-reads one effect's settings; Lavender's effects read theirs together.
    if (server->effects) effects_scene_reload(server->effects);
}

// ScreenShot2's view of the desktop.
static bool screenshot_locked(void *data) {
    const struct server *server = data;
    return server->locked;
}

static size_t screenshot_screens(void *data, struct shot_screen *out, size_t max) {
    struct server *server = data;
    size_t count = 0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (count == max) break;
        if (!output->handle->enabled) continue;
        struct wlr_box box;
        wlr_output_layout_get_box(server->layout, output->handle, &box);
        if (wlr_box_empty(&box)) continue;
        out[count++] = (struct shot_screen){
            .name = output->handle->name,
            .box = {box.x, box.y, box.width, box.height},
            .scale = output->handle->scale,
        };
    }
    return count;
}

static const char *screenshot_active_screen(void *data) {
    return facade_active_output_name(data);
}

static bool screenshot_fill_window(struct server *server, struct window *window, struct kwin_screenshot_window *out) {
    if (!window || !window->surface || !window->surface->mapped || window->minimized || !window_visible(window)) {
        return false;
    }
    const struct window_identity identity = window->ops->get_identity(window);
    const struct wlr_box box = window_layout_box(window);
    double scale = 1.0;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        struct wlr_box output_box, overlap;
        if (!output->handle->enabled) continue;
        wlr_output_layout_get_box(server->layout, output->handle, &output_box);
        if (wlr_box_intersection(&overlap, &box, &output_box) && output->handle->scale > scale) {
            scale = output->handle->scale;
        }
    }
    *out = (struct kwin_screenshot_window){
        .surface = window->surface,
        .xdg = window->handle ? window->handle->base : NULL,
        .title = identity.title,
        .app_id = identity.app_id,
        .scale = scale,
    };
    return true;
}

static bool screenshot_active_window(void *data, struct kwin_screenshot_window *out) {
    struct server *server = data;
    return screenshot_fill_window(server, keyboard_focused_window(server), out);
}

static bool screenshot_window_for_surface(void *data, struct wlr_surface *surface, struct kwin_screenshot_window *out) {
    struct server *server = data;
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (window->surface == surface) return screenshot_fill_window(server, window, out);
    }
    return false;
}

// The interactive screenshot pick (tracker #1040, item 01). screenshot_pick.c decides; this draws the highlight and the
// banner and feeds it the seat's own input.

static bool shot_pick_up(const struct server *server) {
    return shot_pick_active(&server->shot_pick);
}

static enum shot_pick_button shot_pick_button_for(uint32_t button) {
    switch (button) {
    case BTN_LEFT: return SHOT_PICK_BUTTON_LEFT;
    case BTN_RIGHT: return SHOT_PICK_BUTTON_RIGHT;
    case BTN_MIDDLE: return SHOT_PICK_BUTTON_MIDDLE;
    default: return SHOT_PICK_BUTTON_OTHER;
    }
}

static bool shot_pick_window_contains(const struct window *window, double x, double y, struct wlr_box *box) {
    if (!window->surface || !window->surface->mapped || !window_visible(window)) return false;
    *box = window_layout_box(window);
    return wlr_box_contains_point(box, x, y);
}

// What is under (x, y): for a window pick, the topmost visible ordinary window, fullscreen first, then keep-above,
// then the rest in stacking order. Panels, the desktop and the system's own layers are never pickable.
static struct shot_pick_point shot_pick_point_at(struct server *server, double x, double y) {
    struct shot_pick_point point = {.x = x, .y = y};
    if (server->shot_pick.kind != SHOT_PICK_WINDOW) return point;
    for (int pass = 0; pass < 3 && !point.window; pass++) {
        struct window *window;
        wl_list_for_each(window, &server->mapped_windows, mapped_link) {
            const bool in_pass = pass == 0 ? window->fullscreen
                : pass == 1 ? !window->fullscreen && window->keep_above
                : !window->fullscreen && !window->keep_above;
            struct wlr_box box;
            if (in_pass && shot_pick_window_contains(window, x, y, &box)) {
                point.window = window->surface;
                point.window_box = (struct shot_rect){box.x, box.y, box.width, box.height};
                break;
            }
        }
    }
    return point;
}

static void shot_pick_draw(struct server *server) {
    const struct shot_pick_target *hover = &server->shot_pick.hover;
    if (!server->shot_pick_highlight) return;
    wlr_scene_node_set_enabled(&server->shot_pick_highlight->node, hover->any);
    if (hover->any) {
        wlr_scene_rect_set_size(server->shot_pick_highlight, hover->box.width, hover->box.height);
        wlr_scene_node_set_position(&server->shot_pick_highlight->node, hover->box.x, hover->box.y);
    }
}

// Takes the pick off screen. With `report`, the screenshot service hears the outcome (a window, a screen, or a cancel);
// with `restore`, keyboard focus goes back to a window.
static void shot_pick_close(struct server *server, bool report, bool restore) {
    if (server->shot_pick.state == SHOT_PICK_IDLE) return;
    kwin_screenshot_pick_done_fn done = server->shot_pick_done;
    void *token = server->shot_pick_token;
    server->shot_pick_done = NULL;
    server->shot_pick_token = NULL;
    struct wlr_surface *window = NULL;
    const char *screen = NULL;
    char name[SHOT_PICK_NAME_MAX] = "";
    if (server->shot_pick.state == SHOT_PICK_PICKED) {
        window = server->shot_pick.result.window;
        const char *picked = shot_pick_screen_name(&server->shot_pick, &server->shot_pick.result);
        if (picked) {
            snprintf(name, sizeof(name), "%s", picked);
            screen = name;
        }
    }
    shot_pick_cancel(&server->shot_pick);
    server->shot_pick.state = SHOT_PICK_IDLE;
    if (server->shot_pick_highlight) {
        wlr_scene_node_destroy(&server->shot_pick_highlight->node);
        server->shot_pick_highlight = NULL;
    }
    if (server->shot_pick_banner) {
        wlr_scene_node_destroy(&server->shot_pick_banner->node);
        server->shot_pick_banner = NULL;
    }
    if (server->shot_pick_timer) wl_event_source_timer_update(server->shot_pick_timer, 0);
    if (restore) {
        wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
        restore_focus(server);
    }
    if (report && done) done(token, window, screen);
}

// Cancels a pick that is up (lock, prompt) and tells the service.
static void shot_pick_abort(struct server *server) {
    if (!shot_pick_up(server)) return;
    shot_pick_cancel(&server->shot_pick);
    shot_pick_close(server, true, !server->locked);
}

// After an event: a pick that ended reports; one still up redraws.
static void shot_pick_settle(struct server *server) {
    if (shot_pick_up(server)) {
        shot_pick_draw(server);
        return;
    }
    if (server->shot_pick.state == SHOT_PICK_PICKED) {
        wlr_log(WLR_INFO, "Screenshot pick: %s chosen", server->shot_pick.result.window ? "a window" : "a screen");
    } else {
        wlr_log(WLR_INFO, "Screenshot pick: cancelled");
    }
    shot_pick_close(server, true, true);
}

static int shot_pick_timer_tick(void *data) {
    struct server *server = data;
    if (!shot_pick_up(server)) return 0;
    shot_pick_tick(&server->shot_pick, prompt_clock_ms());
    if (shot_pick_up(server)) {
        wl_event_source_timer_update(server->shot_pick_timer, 1000);
        return 0;
    }
    shot_pick_settle(server);
    return 0;
}

static void shot_pick_pointer(struct server *server) {
    wlr_seat_pointer_notify_clear_focus(server->seat);
    const struct shot_pick_point point = shot_pick_point_at(server, server->cursor->x, server->cursor->y);
    if (shot_pick_hover(&server->shot_pick, &point)) shot_pick_draw(server);
}

static void shot_pick_press(struct server *server, uint32_t button, bool pressed) {
    const struct shot_pick_point point = shot_pick_point_at(server, server->cursor->x, server->cursor->y);
    shot_pick_button(&server->shot_pick, shot_pick_button_for(button), pressed, &point);
    shot_pick_settle(server);
}

static void shot_pick_touch(struct server *server, double lx, double ly) {
    // A tap picks what is under the finger.
    const struct shot_pick_point point = shot_pick_point_at(server, lx, ly);
    shot_pick_button(&server->shot_pick, SHOT_PICK_BUTTON_LEFT, true, &point);
    shot_pick_button(&server->shot_pick, SHOT_PICK_BUTTON_LEFT, false, &point);
    shot_pick_settle(server);
}

static bool shot_pick_handle_key(struct server *server, struct wlr_keyboard *keyboard,
        const struct wlr_keyboard_key_event *event) {
    if (!shot_pick_up(server)) return false;
    if (event->state != WL_KEYBOARD_KEY_STATE_PRESSED) return true;
    const xkb_keysym_t sym = xkb_state_key_get_one_sym(keyboard->xkb_state, event->keycode + 8);
    enum shot_pick_key key = SHOT_PICK_KEY_OTHER;
    if (sym == XKB_KEY_Escape) key = SHOT_PICK_KEY_CANCEL;
    else if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter || sym == XKB_KEY_space) key = SHOT_PICK_KEY_ACCEPT;
    const struct shot_pick_point point = shot_pick_point_at(server, server->cursor->x, server->cursor->y);
    shot_pick_key(&server->shot_pick, key, &point);
    shot_pick_settle(server);
    return true;
}

static bool screenshot_pick_begin(void *data, enum shot_pick_kind kind, const char *caller_exe,
        kwin_screenshot_pick_done_fn done, void *token) {
    struct server *server = data;
    // Never under the trusted prompt, or while a question is about to put it up.
    if (server->locked || prompt_up(server) || (server->prompt && trusted_prompt_current(server->prompt))
            || shot_pick_up(server) || !done) {
        return false;
    }
    struct shot_screen screens[SHOT_MAX_SOURCES];
    const size_t count = screenshot_screens(server, screens, SHOT_MAX_SOURCES);
    uint32_t held = 0;
    for (size_t i = 0; i < server->seat->pointer_state.button_count; i++) {
        held |= 1u << shot_pick_button_for(server->seat->pointer_state.buttons[i].button);
    }
    if (!shot_pick_begin(&server->shot_pick, kind, screens, count, held, prompt_clock_ms())) {
        server->shot_pick.state = SHOT_PICK_IDLE;
        return false;
    }
    // As for the prompt: nothing a client started carries on underneath, and focus leaves the clients.
    overview_close(server->overview);
    window_menu_hide(server);
    cancel_switcher(server);
    cancel_touches(server);
    finish_window_grab(server);
    wlr_seat_pointer_end_grab(server->seat);
    wlr_seat_keyboard_end_grab(server->seat);
    wlr_seat_pointer_notify_clear_focus(server->seat);
    wlr_seat_keyboard_notify_clear_focus(server->seat);

    const float color[4] = {0.24f * 0.3f, 0.56f * 0.3f, 0.95f * 0.3f, 0.3f}; // premultiplied
    server->shot_pick_highlight = wlr_scene_rect_create(server->layers[TRUSTED_PROMPT], 1, 1, color);
    if (server->shot_pick_highlight) wlr_scene_node_set_enabled(&server->shot_pick_highlight->node, false);

    // The banner, on the screen with the pointer, names the asking program by its executable.
    struct wlr_output *output = wlr_output_layout_output_at(server->layout, server->cursor->x, server->cursor->y);
    if (!output) output = launcher_output(server);
    struct wlr_box box = {0};
    if (output && output->enabled) wlr_output_layout_get_box(server->layout, output, &box);
    const int width = box.width - 32 > 720 ? 720 : box.width - 32;
    if (width > 120) {
        char text[512];
        shot_pick_banner(kind, caller_exe, text, sizeof(text));
        const double scale = output->scale > 3 ? 3 : output->scale < 1 ? 1 : output->scale;
        struct wlr_buffer *pixels = switcher_text_buffer(text, width, 40, scale, true, true, false);
        if (pixels) {
            server->shot_pick_banner = wlr_scene_buffer_create(server->layers[TRUSTED_PROMPT], pixels);
            wlr_buffer_drop(pixels);
        }
        if (server->shot_pick_banner) {
            server->shot_pick_banner->point_accepts_input = prompt_pass_pointer;
            wlr_scene_buffer_set_dest_size(server->shot_pick_banner, width, 40);
            wlr_scene_node_set_position(&server->shot_pick_banner->node, box.x + (box.width - width) / 2,
                box.y + 24);
        }
    }
    if (!server->shot_pick_highlight || !server->shot_pick_banner) {
        // Without the banner the person would not know who asks: refuse rather than pick unannounced.
        wlr_log(WLR_ERROR, "Screenshot pick: nothing to show it on, refusing");
        shot_pick_cancel(&server->shot_pick);
        shot_pick_close(server, false, true);
        return false;
    }
    if (!server->shot_pick_timer) {
        server->shot_pick_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
            shot_pick_timer_tick, server);
    }
    if (server->shot_pick_timer) wl_event_source_timer_update(server->shot_pick_timer, 1000);
    server->shot_pick_done = done;
    server->shot_pick_token = token;
    wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "crosshair");
    const struct shot_pick_point point = shot_pick_point_at(server, server->cursor->x, server->cursor->y);
    shot_pick_hover(&server->shot_pick, &point);
    shot_pick_draw(server);
    wlr_log(WLR_INFO, "Screenshot pick: a %s for %s", kind == SHOT_PICK_SCREEN ? "screen" : "window",
        caller_exe && caller_exe[0] ? caller_exe : "an unknown program");
    return true;
}

static void screenshot_pick_cancel(void *data) {
    struct server *server = data;
    shot_pick_cancel(&server->shot_pick);
    shot_pick_close(server, false, !server->locked);
}

// org.mytop.Carabiner.Displays: only the settings program this compositor started may change displays.
static bool facade_displays_authorized(void *data, int pid) {
    const struct server *server = data;
    if (server->locked || !server->settings_client) {
        return false;
    }
    pid_t client_pid = 0;
    wl_client_get_credentials(server->settings_client, &client_pid, NULL, NULL);
    return client_pid > 0 && client_pid == pid;
}

struct rules_visit {
    void (*fn)(void *fn_data, const char *exe, const char *call);
    void *fn_data;
};

static void facade_rules_visit(void *data, const char *exe, enum caller_call call) {
    struct rules_visit *visit = data;
    visit->fn(visit->fn_data, exe, caller_call_name(call));
}

static void facade_caller_rules_foreach(void *data, void (*fn)(void *fn_data, const char *exe, const char *call),
        void *fn_data) {
    struct server *server = data;
    struct rules_visit visit = {fn, fn_data};
    caller_rules_foreach_always(server->caller_rules, facade_rules_visit, &visit);
}

static bool facade_caller_rules_revoke(void *data, const char *exe, const char *call_name) {
    struct server *server = data;
    enum caller_call call;
    if (!caller_call_from_name(call_name, &call) || !caller_rules_revoke(server->caller_rules, exe, call)) return false;
    wlr_log(WLR_INFO, "Allow rule revoked in Settings: %s for %s", call_name, exe);
    if (server->caller_rules_path[0] && !caller_rules_save(server->caller_rules, server->caller_rules_path)) {
        wlr_log(WLR_ERROR, "Could not save the allow rules to %s", server->caller_rules_path);
    }
    return true;
}

static void facade_displays_foreach(void *data, output_management_info_fn fn, void *fn_data) {
    const struct server *server = data;
    output_management_foreach(server->output_management, fn, fn_data);
}

static bool facade_displays_apply(void *data, const struct output_management_request *requests, size_t count,
        char *reason, size_t reason_size) {
    const struct server *server = data;
    return output_management_apply_requests(server->output_management, requests, count, reason, reason_size);
}

static size_t facade_displays_capture(void *data, struct output_management_request *requests, size_t max) {
    const struct server *server = data;
    return output_management_capture(server->output_management, requests, max);
}

static bool facade_display_lid_disabled(void *data, const char *name) {
    const struct server *server = data;
    const struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (!strcmp(output->handle->name, name)) {
            return output->lid_disabled;
        }
    }
    return false;
}

static bool output_management_is_internal(void *data, struct wlr_output *handle) {
    (void)data;
    return output_is_internal_panel(handle);
}

static uint32_t output_auto_rotate_policy(const struct server *server, const struct wlr_output *handle);
static void set_output_auto_rotate_policy(struct server *server, const struct wlr_output *handle, uint32_t policy);
static void apply_auto_rotation(struct server *server);

static bool output_management_can_auto_rotate(void *data, struct wlr_output *handle) {
    const struct server *server = data;
    return output_is_internal_panel(handle) && auto_rotate_has_accelerometer(server->auto_rotate);
}

static uint32_t output_management_get_auto_rotate(void *data, struct wlr_output *handle) {
    return output_auto_rotate_policy(data, handle);
}

static void output_management_set_auto_rotate(void *data, struct wlr_output *handle, uint32_t policy) {
    struct server *server = data;
    set_output_auto_rotate_policy(server, handle, policy);
    apply_auto_rotation(server);
}

static void facade_nightlight_schedule(void *data, const struct nightlight_schedule *schedule) {
    struct server *server = data;
    server->nightlight_schedule = *schedule;
    nightlight_apply(server, false);
}

static uint32_t saved_tablet_mode_override(void);

// Window policy settings from kwinrc (piece E of tracker #1017): read at start and on org.kde.KWin.reconfigure,
// which KDE's Window Behavior and Screen Edges pages call after saving.
static char *read_config_text(const char *name) {
    char path[PATH_MAX];
    if (!kconfig_config_path(name, path, sizeof(path))) return NULL;
    FILE *file = fopen(path, "r");
    if (!file) return NULL;
    const size_t limit = 256 * 1024;
    char *text = calloc(1, limit + 1);
    if (text) {
        const size_t length = fread(text, 1, limit, file);
        text[length] = '\0';
    }
    fclose(file);
    return text;
}

static void window_policy_reload(struct server *server) {
    char *kwinrc = read_config_text("kwinrc");
    tiling_config_from_kwinrc(kwinrc, &server->tiling);
    window_options_from_kwinrc(kwinrc, &server->window_options);
    struct screen_edges_config edge_config;
    screen_edges_config_from_kwinrc(kwinrc, &edge_config);
    free(kwinrc);
    for (int edge = 0; edge < SCREEN_EDGE_COUNT; edge++) {
        // Lavender has no activities. The effect corners open piece C's Overview and Present Windows.
        if (edge_config.actions[edge] == SCREEN_EDGE_ACTION_ACTIVITY_MANAGER) {
            edge_config.actions[edge] = SCREEN_EDGE_ACTION_NONE;
        }
    }
    screen_edges_set_config(&server->screen_edges, &edge_config);
    update_screen_edge_layout(server);

    char *rules_text = read_config_text("kwinrulesrc");
    struct window_rules rules;
    if (window_rules_parse(rules_text, &rules)) {
        window_rules_free(&server->window_rules);
        server->window_rules = rules;
    }
    free(rules_text);
    struct window *window, *next;
    wl_list_for_each_safe(window, next, &server->mapped_windows, mapped_link) {
        apply_window_rules(window, false);
    }
}

// Legacy X11 App Support (piece K, K25): kwinrc [Xwayland], read at start, on org.kde.KWin.reconfigure and on
// KConfig's change notice for kwinrc.
static void xwayland_settings_reload(void *data) {
    struct server *server = data;
    char *kwinrc = read_config_text("kwinrc");
    struct xwayland_settings settings;
    xwayland_settings_from_kwinrc(kwinrc, &settings);
    free(kwinrc);
    xwayland_listen_set_settings(server->xwayland_listen, &settings);
}

// The Xwayland server's client, so shared keys can reach it; NULL while it isn't running.
static struct wl_client *xwayland_client(struct server *server) {
#if WLR_HAS_XWAYLAND
    if (server->xwayland && server->xwayland->server) return server->xwayland->server->client;
#else
    (void)server;
#endif
    return NULL;
}

// Whether keys may be shared with X11 apps now: never while locked or into a password or other secret field.
static bool xwayland_sharing_allowed(struct server *server) {
    if (server->locked) return false;
    const struct text_input *field = focused_text_input(server);
    return !field || !xwayland_settings_field_is_secret(field->input->current.content_type.hint,
        field->input->current.content_type.purpose);
}

static void facade_reconfigure(void *data) {
    struct server *server = data;
    xwayland_settings_reload(server);
    window_policy_reload(server);
    if (server->form_factor) {
        form_factor_load_override(server->form_factor, saved_tablet_mode_override());
    }
    touch_edges_reload(server);
    char input_method[PATH_MAX];
    configured_input_method(input_method, sizeof(input_method));
    if (strcmp(input_method, server->input_method_desktop) != 0) {
        server->input_method_restarts = (struct input_method_restarts){0};
        start_input_method(server);
    }
    nightlight_reload(server);
    nightlight_apply(server, false);
    virtual_desktops_reload_settings(server->desktops);
    effects_scene_reload(server->effects);
}

// Show desktop (the panel's Show Desktop button): every window on this
// workspace is minimized, and the same windows come back when it is toggled off.
static bool facade_showing_desktop(void *data) {
    const struct server *server = data;
    return server->showing_desktop;
}

static void facade_set_showing_desktop(void *data, bool showing) {
    struct server *server = data;
    if (showing == server->showing_desktop || server->locked) {
        return;
    }
    enum { MAX_SHOWN = 256 };
    struct window *affected[MAX_SHOWN];
    size_t count = 0;
    struct window *window;
    wl_list_for_each(window, &server->mapped_windows, mapped_link) {
        if (count < MAX_SHOWN && (showing
                ? window_on_current_desktop(window) && !window->minimized && window->surface->mapped
                : window->hidden_by_show_desktop)) {
            affected[count++] = window;
        }
    }
    for (size_t i = 0; i < count; i++) {
        if (showing) {
            minimize_window(affected[i]);
            affected[i]->hidden_by_show_desktop = affected[i]->minimized;
        } else {
            affected[i]->hidden_by_show_desktop = false;
            restore_window(affected[i]);
        }
    }
    server->showing_desktop = showing;
    if (!showing && count > 0) {
        focus_window(server, affected[0]);
    }
    kwin_facade_showing_desktop_changed(server->kwin_facade);
}

static bool facade_tablet_mode(void *data) {
    const struct server *server = data;
    return server->form_factor && form_factor_engaged(server->form_factor);
}

// Touch Mode, kept where KDE keeps it: kwinrc [Input] TabletMode (auto, on or
// off), which the stock General Behaviour settings page writes before calling
// org.kde.KWin.reconfigure. The shell can also change it through
// mytop_form_factor_v1.set_override; Carabiner then writes the same key.
static const char *const tablet_mode_names[] = {"auto", "on", "off"};

static uint32_t tablet_mode_from_word(const char *word) {
    return !strcmp(word, "on") ? 1 : !strcmp(word, "off") ? 2 : 0;
}

static uint32_t saved_tablet_mode_override(void) {
    char path[PATH_MAX], word[16];
    const bool have_path = kconfig_config_path("kwinrc", path, sizeof(path));
    if (have_path && kconfig_file_value(path, "Input", "TabletMode", word, sizeof(word))) {
        return tablet_mode_from_word(word);
    }
    // Lavender kept this in ~/.config/mytop/tablet-mode before; move a saved
    // choice into kwinrc once and leave the old file alone.
    FILE *file = mytop_config_open("tablet-mode");
    if (!file) {
        return 0;
    }
    word[0] = '\0';
    if (fscanf(file, "%15s", word) != 1) {
        word[0] = '\0';
    }
    fclose(file);
    const uint32_t mode = tablet_mode_from_word(word);
    if (word[0] && have_path && !kconfig_file_set_value(path, "Input", "TabletMode", tablet_mode_names[mode])) {
        wlr_log(WLR_ERROR, "Could not move the tablet mode setting into kwinrc");
    }
    return mode;
}

static void form_factor_override_changed(void *data, uint32_t mode) {
    (void)data;
    char path[PATH_MAX];
    if (mode < 3 && !(kconfig_config_path("kwinrc", path, sizeof(path))
            && kconfig_file_set_value(path, "Input", "TabletMode", tablet_mode_names[mode]))) {
        wlr_log(WLR_ERROR, "Could not save the tablet mode setting");
    }
}

// Automatic rotation follows KWin: each output has a policy (never, in tablet
// mode, always), set from the stock Display Configuration page through
// kde_output_management_v2. The built-in panel defaults to "in tablet mode",
// other outputs to "never". Only the built-in panel ever rotates. The
// accelerometer is claimed only while some panel wants it. A quick lock
// (~/.config/mytop/rotation-lock holds "on", used by Lilac's quick settings)
// stops all automatic rotation.
static bool rotation_locked(void) {
    FILE *file = mytop_config_open("rotation-lock");
    if (!file) {
        return false;
    }
    char word[16] = "";
    if (fscanf(file, "%15s", word) != 1) {
        word[0] = '\0';
    }
    fclose(file);
    return !strcmp(word, "on");
}

static void load_auto_rotate_policies(struct server *server) {
    server->auto_rotate_policy_count = 0;
    FILE *file = mytop_config_open("auto-rotate");
    if (!file) {
        return;
    }
    char name[64];
    unsigned policy;
    while (server->auto_rotate_policy_count < sizeof(server->auto_rotate_policies) / sizeof(server->auto_rotate_policies[0])
            && fscanf(file, "%63s %u", name, &policy) == 2) {
        if (policy > AUTO_ROTATE_POLICY_ALWAYS) {
            continue;
        }
        snprintf(server->auto_rotate_policies[server->auto_rotate_policy_count].name,
            sizeof(server->auto_rotate_policies[0].name), "%s", name);
        server->auto_rotate_policies[server->auto_rotate_policy_count++].policy = policy;
    }
    fclose(file);
}

static uint32_t output_auto_rotate_policy(const struct server *server, const struct wlr_output *handle) {
    for (size_t i = 0; i < server->auto_rotate_policy_count; i++) {
        if (!strcmp(server->auto_rotate_policies[i].name, handle->name)) {
            return server->auto_rotate_policies[i].policy;
        }
    }
    return output_is_internal_panel(handle) ? AUTO_ROTATE_POLICY_IN_TABLET_MODE : AUTO_ROTATE_POLICY_NEVER;
}

static void set_output_auto_rotate_policy(struct server *server, const struct wlr_output *handle, uint32_t policy) {
    size_t i = 0;
    while (i < server->auto_rotate_policy_count && strcmp(server->auto_rotate_policies[i].name, handle->name)) {
        i++;
    }
    if (i == server->auto_rotate_policy_count) {
        if (i == sizeof(server->auto_rotate_policies) / sizeof(server->auto_rotate_policies[0])) {
            i--; // full: the last entry makes room
        } else {
            server->auto_rotate_policy_count++;
        }
        snprintf(server->auto_rotate_policies[i].name, sizeof(server->auto_rotate_policies[i].name), "%s",
            handle->name);
    }
    server->auto_rotate_policies[i].policy = policy;
    char text[sizeof(server->auto_rotate_policies) / sizeof(server->auto_rotate_policies[0]) * 80] = "";
    size_t used = 0;
    for (size_t j = 0; j < server->auto_rotate_policy_count; j++) {
        used += (size_t)snprintf(text + used, sizeof(text) - used, "%s %u\n",
            server->auto_rotate_policies[j].name, server->auto_rotate_policies[j].policy);
    }
    if (!mytop_config_write("auto-rotate", text)) {
        wlr_log(WLR_ERROR, "Could not save the automatic rotation setting");
    }
}

static void apply_auto_rotation(struct server *server) {
    const bool tablet_mode = server->form_factor && form_factor_engaged(server->form_factor);
    const bool locked = rotation_locked();
    bool any_wanted = false;
    struct output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (output_is_internal_panel(output->handle) && output->handle->enabled && !locked
                && auto_rotate_policy_wants(output_auto_rotate_policy(server, output->handle), tablet_mode)) {
            any_wanted = true;
        }
    }
    any_wanted = any_wanted && server->auto_rotate;
    auto_rotate_set_wanted(server->auto_rotate, any_wanted);
    wl_list_for_each(output, &server->outputs, link) {
        struct wlr_output *handle = output->handle;
        if (!output_is_internal_panel(handle) || !handle->enabled) {
            continue;
        }
        const bool wanted = any_wanted
            && auto_rotate_policy_wants(output_auto_rotate_policy(server, handle), tablet_mode);
        const struct output_settings *settings = output_config_lookup(server->output_config, handle->name);
        enum wl_output_transform wanted_transform = settings && settings->has_transform
            ? settings->transform : WL_OUTPUT_TRANSFORM_NORMAL;
        if (wanted && server->sensor_valid) {
            wanted_transform = server->sensor_transform;
        }
        if (handle->transform == wanted_transform) {
            continue;
        }
        struct wlr_output_state state;
        wlr_output_state_init(&state);
        wlr_output_state_set_transform(&state, wanted_transform);
        const bool committed = wlr_output_commit_state(handle, &state);
        wlr_output_state_finish(&state);
        if (committed) {
            wlr_log(WLR_INFO, "%s rotated (transform %d)", handle->name, wanted_transform);
            output_arrangement_applied(output);
        } else {
            wlr_log(WLR_ERROR, "Could not rotate %s", handle->name);
        }
    }
}

static void sensor_orientation_changed(void *data, bool valid, int transform) {
    struct server *server = data;
    server->sensor_valid = valid;
    server->sensor_transform = transform;
    apply_auto_rotation(server);
}

static void form_factor_state_changed(void *data) {
    struct server *server = data;
    apply_auto_rotation(server);
    if (!facade_tablet_mode(server)) {
        if (server->switcher_touch_output) cancel_switcher(server);
        else server->switcher_epoch++;
    }
    kwin_facade_tablet_mode_changed(server->kwin_facade);
}

static void launch_pointer(void *data, struct launch_session_pointer *pointer) {
    struct server *server = data;
    pointer->x = server->cursor->x;
    pointer->y = server->cursor->y;
    pointer->hidden = server->locked;
    pointer->scale = 1.0f;
    struct wlr_output *output = wlr_output_layout_output_at(server->layout, server->cursor->x, server->cursor->y);
    struct wlr_box box = {0};
    if (output) {
        wlr_output_layout_get_box(server->layout, output, &box);
        pointer->scale = output->scale;
    }
    if (wlr_box_empty(&box)) {
        box = (struct wlr_box){.x = (int)server->cursor->x - 4096, .y = (int)server->cursor->y - 4096,
            .width = 8192, .height = 8192};
    }
    pointer->box_x = box.x;
    pointer->box_y = box.y;
    pointer->box_width = box.width;
    pointer->box_height = box.height;
}

static const char *launch_active_app_id(void *data) {
    struct server *server = data;
    struct window *window = keyboard_focused_window(server);
    return window ? window->ops->get_identity(window).app_id : NULL;
}

static void launch_track_child(void *data, pid_t pid) {
    struct server *server = data;
    struct child_process *child = calloc(1, sizeof(*child));
    if (!child) {
        // Not tracked: SIGCHLD stays set to reap through the child list only, so kill it now.
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        return;
    }
    child->pid = pid;
    wl_list_insert(&server->children, &child->link);
}

static void headless_host_disconnected(void *data) {
    struct server *server = data;
    // The Android/local host owns this virtual seat. Its disappearance
    // stops the compositor, rather than leaving an invisible live desktop.
    server->desktop_session_status = EXIT_FAILURE;
    wl_display_terminate(server->display);
}

int main(int argc, char *argv[]) {
    struct server server = {.compartment_socket = -1, .custom_snap_tile = -1, .headless_host_fd = -1,
        .private_channel = -1};
    tiling_config_defaults(&server.tiling);
    window_options_defaults(&server.window_options);
    {
        struct screen_edges_config edge_config;
        screen_edges_config_defaults(&edge_config);
        screen_edges_init(&server.screen_edges, &edge_config);
    }
    int lock_fd = -1;
    bool help = argc == 2 && strcmp(argv[1], "--help") == 0;
    if (help || !parse_options(&server, &lock_fd, argc, argv)) {
        fprintf(help ? stdout : stderr, "Usage: mytop-compositor [--lock-fd FD | --locker PATH] [--terminal PATH] "
            "[--launcher PATH | --launcher-output PATH] [--runner PATH] [--wpctl PATH] [--shell-panel PATH | --panel PATH --panel-config PATH [--panel-style PATH]] "
            "[--notifications PATH] [--polkit-agent PATH] [--desktop-session PATH] [--private-desktop-session PATH] "
            "[--session-menu PATH] [--confirm-exit PATH] [--exit-shortcut on] [--lavender-lock-shortcut on] [--super-launcher-shortcut on] [--output-scale FACTOR] [--touch-output NAME] "
            "[--activation-environment PATH] [--idle-lock SECONDS] [--open-home PATH] [--capture-client PATH]... [--compartment-view-fd FD]... [--compartment-viewer PATH] "
            "[--portal-capture-launcher PATH --portal-capture-backend PATH] [--headless-host-fd FD]"
#if defined(MYTOP_HAVE_LOGIND) && WLR_HAS_SESSION
            " [--direct-logind on]"
#endif
#if WLR_HAS_XWAYLAND
            " [--xwayland on] [--xwayland auto]"
#endif
            "\n");
        return help ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    server.output_scale_explicit = server.output_scale != 0;
    if (!server.output_scale) {
        server.output_scale = 1.0f;
    }
    wlr_log_init(WLR_INFO, NULL);
    input_config_load(&server.input_config);
    // Changing input devices is display-control class: the same caller check as org.mytop.Carabiner.Displays.
    const struct kwin_input_devices_callbacks input_devices_callbacks = {
        .data = &server, .authorized = facade_displays_authorized,
    };
    server.input_devices = kwin_input_devices_create(&input_devices_callbacks, &server.input_config, NULL);
    server.keyboard_repeat_rate = integer_setting("MYTOP_KEYBOARD_REPEAT_RATE", 25, 0, 100);
    server.keyboard_repeat_delay = integer_setting("MYTOP_KEYBOARD_REPEAT_DELAY_MS", 600, 0, 5000);
    const struct keyboard_layouts_events keyboard_layout_events = {.data = &server,
        .layout_changed = keyboard_layout_changed};
    server.keyboard_layouts = keyboard_layouts_create(&keyboard_layout_events, server.keyboard_repeat_rate,
        server.keyboard_repeat_delay);
    server.keyboard_a11y = keyboard_a11y_create();
    keyboard_a11y_reload(server.keyboard_a11y);
    update_keyboard_a11y_masks(&server);
    int status = EXIT_FAILURE;
    struct sleep_logind *sleep = NULL;
    bool listening = false;
    char preferred_connector[128];
    wl_list_init(&server.devices);
    wl_list_init(&server.tablet_switches);
    wl_list_init(&server.pen_tablets);
    wl_list_init(&server.text_inputs);
    wl_list_init(&server.touch_contacts);
    wl_list_init(&server.mapped_windows);
    wl_list_init(&server.xdg_decorations);
    wl_list_init(&server.outputs);
    wl_list_init(&server.layer_surfaces);
    wl_list_init(&server.lock_surfaces);
    wl_list_init(&server.shell_lock_resources);
    wl_list_init(&server.children);
    server.display = wl_display_create();
    if (!server.display) {
        return status;
    }
    struct wl_event_loop *loop = wl_display_get_event_loop(server.display);
    struct wlr_session *direct_session = NULL;
    // Hosted mode cannot discover a DRM or nested host display even if the
    // launch environment accidentally requests one. One virtual backend only.
    if (server.hosted_headless) setenv("WLR_RENDERER", "pixman", 1);
    struct wlr_backend *backend = server.hosted_headless ? wlr_headless_backend_create(loop)
        : server.require_direct_logind ? direct_logind_backend_create(loop, &direct_session)
        : wlr_backend_autocreate(loop, NULL);
    if (!backend) {
        goto cleanup;
    }
    if (server.hosted_headless) server.headless_backend = backend;
    server.renderer = wlr_renderer_autocreate(backend);
    if (!server.renderer || !wlr_renderer_init_wl_display(server.renderer, server.display)) {
        goto cleanup;
    }
    server.allocator = wlr_allocator_autocreate(backend, server.renderer);
    server.layout = wlr_output_layout_create(server.display);
    server.scene = wlr_scene_create();
    if (!server.allocator || !server.layout || !server.scene) {
        goto cleanup;
    }
    for (size_t i = 0; i < SCENE_LAYER_COUNT; i++) {
        server.layers[i] = wlr_scene_tree_create(&server.scene->tree);
        if (!server.layers[i]) {
            goto cleanup;
        }
    }
    wlr_scene_node_set_enabled(&server.layers[LOCK]->node, false);
    {
        const struct effects_scene_host effects_host = {.data = &server, .locked = effects_locked};
        server.effects = effects_scene_create(wl_display_get_event_loop(server.display), &effects_host);
    }
    // The output list is ready by now (a11y_load_settings schedules frames on it).
    server.a11y_render = a11y_render_create(server.renderer, server.allocator);
    a11y_state_init(&server.a11y, server.effects ? effects_scene_config(server.effects)->zoom_initial : 1.0);
    a11y_load_settings(&server);
    {
        const struct blur_host blur_host = {.data = &server, .loaded = blur_effect_loaded, .config = blur_effects_config};
        server.blur = blur_manager_create(server.display, server.renderer, server.allocator, server.scene, &blur_host);
    }
    if (server.effects) effects_scene_set_changed_handler(server.effects, effects_loaded_changed, &server);

    {
        const struct overview_callbacks overview_callbacks = {.data = &server, .activate = overview_activate,
            .close_window = overview_close_window, .select_desktop = overview_select_desktop,
            .move_to_desktop = overview_move_to_desktop};
        server.overview = overview_create(wl_display_get_event_loop(server.display),
            server.layers[WINDOW_SWITCHER], &overview_callbacks);
    }
    server.scene_layout = wlr_scene_attach_output_layout(server.scene, server.layout);
    server.cursor = wlr_cursor_create();
    {
        // KWin's rule (piece K, K24): XCURSOR_THEME and XCURSOR_SIZE when both are set, else kcminputrc [Mouse].
        char *kcminputrc = read_config_text("kcminputrc");
        cursor_theme_initial(getenv("XCURSOR_THEME"), getenv("XCURSOR_SIZE"), kcminputrc, &server.cursor_choice);
        free(kcminputrc);
        server.cursor_theme = cursor_theme_manager_create(&server.cursor_choice);
    }
    server.seat = wlr_seat_create(server.display, "seat0");
    server.idle_notifier = wlr_idle_notifier_v1_create(server.display);
    server.idle_inhibit = wlr_idle_inhibit_v1_create(server.display);
    if (!server.scene_layout || !server.cursor || !server.cursor_theme || !server.seat
            || !server.idle_notifier || !server.idle_inhibit) {
        goto cleanup;
    }
    server.relative_pointer = wlr_relative_pointer_manager_v1_create(server.display);
    server.xwayland_listen = xwayland_listen_create(server.seat);
    xwayland_settings_reload(&server);
    wlr_cursor_attach_output_layout(server.cursor, server.layout);
    wlr_cursor_set_xcursor(server.cursor, server.cursor_theme, "default");
    struct wlr_xdg_shell *xdg = wlr_xdg_shell_create(server.display, 6);
    server.activation = wlr_xdg_activation_v1_create(server.display);
    struct wlr_cursor_shape_manager_v1 *cursor_shape = wlr_cursor_shape_manager_v1_create(server.display, 1);
    struct wlr_xdg_foreign_registry *foreign_registry = wlr_xdg_foreign_registry_create(server.display);
    struct wlr_xdg_decoration_manager_v1 *decorations = wlr_xdg_decoration_manager_v1_create(server.display);
    struct wlr_layer_shell_v1 *layer_shell = wlr_layer_shell_v1_create(server.display, 5);
    struct wlr_compositor *compositor;
    if (!xdg || !server.activation || !cursor_shape || !decorations || !layer_shell || !foreign_registry
            || !wlr_xdg_foreign_v2_create(server.display, foreign_registry)
            || !(compositor = wlr_compositor_create(server.display, 5, server.renderer))
            || !wlr_subcompositor_create(server.display)
            || !wlr_viewporter_create(server.display)
            || !wlr_fractional_scale_manager_v1_create(server.display, 1)
            || !wlr_data_device_manager_create(server.display)
            || !wlr_primary_selection_v1_device_manager_create(server.display)
            || !(server.output_manager = wlr_xdg_output_manager_v1_create(server.display, server.layout))) {
        goto cleanup;
    }
    // Hosted arrangements belong to the local host, not physical display profiles.
    if (!server.hosted_headless) {
        server.output_config = output_config_load();
        setups_load(&server);
    }
    {
        const struct dpms_host dpms_host = {dpms_lookup, dpms_supported, dpms_is_on, dpms_request, &server};
        server.dpms = dpms_create(server.display, &dpms_host);
    }
    server.output_order = output_order_create(server.display,
        output_config_primary(preferred_connector, sizeof(preferred_connector)));
    if (!server.output_order) {
        goto cleanup;
    }
    {
        const struct output_management_host management_host = {
            .data = &server,
            .tier = output_management_tier_of,
            .busy = output_management_busy,
            .get_priority = output_management_get_priority,
            .set_priority = output_management_set_priority,
            .prepare_enable = output_management_prepare_enable,
            .attach = output_management_attach,
            .detach = output_management_detach,
            .applied = output_management_applied,
            .is_internal = output_management_is_internal,
            .can_auto_rotate = output_management_can_auto_rotate,
            .get_auto_rotate = output_management_get_auto_rotate,
            .set_auto_rotate = output_management_set_auto_rotate,
        };
        server.output_management = output_management_create(server.display, server.layout, &management_host);
        if (!server.output_management) {
            goto cleanup;
        }
    }
    if ((lock_fd >= 0 || server.locker) && !install_session_lock(&server, lock_fd)) {
        goto cleanup;
    }
    if (server.portal_launcher && !install_portal_capture(&server)) {
        wlr_log(WLR_ERROR, "Could not initialize the private portal capture connection");
        goto cleanup;
    }
    if (!server.hosted_headless && !server.settings_app && access("/usr/bin/lavender-settings", X_OK) == 0) {
        server.settings_app = "/usr/bin/lavender-settings";
    }
    if (!server.hosted_headless && !server.screenshot_tool && !server.portal_launcher && access("/usr/libexec/mytop-screenshot", X_OK) == 0) {
        server.screenshot_tool = "/usr/libexec/mytop-screenshot";
    }
    if (server.screenshot_tool && !server.portal_launcher && !install_screenshot_capture(&server)) {
        wlr_log(WLR_ERROR, "Could not set up screenshots; the Print key stays off");
        server.screenshot_tool = NULL;
    }
    // Kept in kwinrc [Desktops], shared with KDE on the same install.
    char desktops_config[4096];
    server.desktops = virtual_desktops_create(kconfig_config_path("kwinrc", desktops_config, sizeof(desktops_config))
        ? desktops_config : NULL);
    if (!server.desktops) {
        wlr_log(WLR_ERROR, "Could not set up virtual desktops");
        goto cleanup;
    }
    server.desktops_listener = (struct virtual_desktops_listener){
        .data = &server, .created = desktop_created, .removed = desktop_removed};
    virtual_desktops_add_listener(server.desktops, &server.desktops_listener);
    server.desktops_dbus = kwin_virtual_desktops_create(server.desktops,
        &(struct kwin_virtual_desktops_host){.data = &server, .activate = activate_panel_workspace});
    if (server.panel || server.private_desktop_session) {
        server.taskbar = wlr_foreign_toplevel_manager_v1_create(server.display);
        if (!server.taskbar) {
            wlr_log(WLR_ERROR, "Could not create the panel taskbar interface");
        }
        server.workspaces = workspace_server_create(server.display, server.desktops,
            activate_panel_workspace, &server);
        if (!server.workspaces) {
            wlr_log(WLR_ERROR, "Could not create the panel workspace interface");
        }
        if (server.private_desktop_session && (!server.taskbar || !server.workspaces)) {
            goto cleanup;
        }
    }
    if (server.private_desktop_session && server.locker) {
        server.shell_lock_global = wl_global_create(server.display, &mytop_shell_lock_v1_interface, 2,
            &server, bind_shell_lock);
        if (!server.shell_lock_global) {
            goto cleanup;
        }
    }
    if (server.private_desktop_session) {
        const struct global_shortcuts_host shortcuts_host = {
            .data = &server,
            .authorized_client = private_shell_client,
            .locked = global_shortcuts_locked,
        };
        const struct plasma_shell_host shell_host = {
            .data = &server,
            .authorized_client = private_shell_client,
            .changed = shell_surface_changed,
        };
        server.plasma_shell = plasma_shell_create(server.display, &shell_host);
        if (!server.plasma_shell) goto cleanup;
        const struct activation_feedback_host feedback_host = {
            .data = &server,
            .authorized_client = private_shell_client,
        };
        server.activation_feedback = activation_feedback_create(server.display, &feedback_host);
        if (!server.activation_feedback) goto cleanup;
        const struct kde_keystate_host keystate_host = {.data = &server, .may_see_pressed = keystate_may_see_pressed};
        server.keystate = kde_keystate_create(server.display, &keystate_host);
        const struct session_management_host session_host = {
            .data = &server,
            .owner = session_owner,
            .toplevel = session_toplevel,
            .committed = session_committed,
            .capture = session_capture,
        };
        // Optional: without it apps start where the compositor places new windows.
        server.session_management = session_management_create(server.display, &session_host, NULL);
        if (!server.session_management) wlr_log(WLR_ERROR, "Session restore is unavailable");
        server.global_shortcuts = global_shortcuts_create(server.display, &shortcuts_host);
        if (!server.global_shortcuts) {
            goto cleanup;
        }
        // Optional: without a session bus or with the name taken the session
        // simply has no D-Bus shortcut service.
        if (!kconfig_config_path("mytop/global-shortcuts", server.global_shortcuts_path,
                sizeof(server.global_shortcuts_path))) {
            server.global_shortcuts_path[0] = '\0';
        }
        const struct kglobalaccel_host_callbacks accel_callbacks = {
            .data = &server,
            .locked = global_shortcuts_locked,
            .access = accel_access,
            .store_path = server.global_shortcuts_path[0] ? server.global_shortcuts_path : NULL,
        };
        server.caller_rules = caller_rules_create();
        server.prompt = trusted_prompt_create(server.caller_rules);
        {
            // Kept in the compositor's own state directory: Lavender's private one during a Lavender session.
            const char *state = getenv("XDG_STATE_HOME");
            const char *home = getenv("HOME");
            if (state && state[0] == '/') {
                snprintf(server.caller_rules_path, sizeof(server.caller_rules_path), "%s/carabiner/caller-rules", state);
            } else if (home && home[0] == '/') {
                snprintf(server.caller_rules_path, sizeof(server.caller_rules_path),
                    "%s/.local/state/carabiner/caller-rules", home);
            }
            if (server.caller_rules && server.caller_rules_path[0]) {
                const size_t loaded = caller_rules_load(server.caller_rules, server.caller_rules_path);
                if (loaded) wlr_log(WLR_INFO, "Trusted prompt: %zu allow rule(s) kept from earlier sessions", loaded);
            }
        }
        server.kglobalaccel = kglobalaccel_host_create(wl_display_get_event_loop(server.display), &accel_callbacks);
        kglobalaccel_host_set_trace(server.kglobalaccel, key_trace_enabled());
        register_layout_shortcuts(&server);
        struct wlr_data_control_manager_v1 *data_control = wlr_data_control_manager_v1_create(server.display);
        struct wlr_ext_data_control_manager_v1 *ext_data_control =
            wlr_ext_data_control_manager_v1_create(server.display, 1);
        if (!data_control || !ext_data_control) {
            goto cleanup;
        }
        server.data_control_global = data_control->global;
        server.ext_data_control_global = ext_data_control->global;
        const struct virtual_keyboard_host keyboard_host = {
            .data = &server,
            .authorized_client = private_shell_client,
        };
        server.virtual_keyboard = virtual_keyboard_create(server.display, &keyboard_host);
        if (!server.virtual_keyboard) {
            goto cleanup;
        }
        const struct input_method_v1_host input_method_host = {
            .data = &server,
            .authorized_client = input_method_authorized_client,
            .commit_string = input_method_commit_string,
            .preedit_string = input_method_preedit_string,
            .delete_surrounding_text = input_method_delete_surrounding,
            .keysym = input_method_keysym,
            .context_closed = input_method_context_closed,
            .preedit_cursor = input_method_preedit_cursor,
            .preedit_styling = input_method_preedit_styling,
            .keyboard_grabbed = input_method_keyboard_grabbed,
            .key = input_method_key,
            .modifiers = input_method_modifiers,
        };
        // Optional, like the other KDE services: without it there is no on-screen keyboard.
        server.input_method = input_method_v1_create(server.display, &input_method_host);
        const struct input_panel_host input_panel_host = {
            .data = &server,
            .authorized_client = input_method_authorized_client,
            .mode_set = input_panel_mode_set,
            .committed = input_panel_committed,
            .removed = input_panel_removed,
        };
        server.input_panel_tree = wlr_scene_tree_create(server.layers[OVERLAY]);
        server.input_panel = server.input_panel_tree ? input_panel_create(server.display, &input_panel_host) : NULL;
        const struct form_factor_host form_factor_host = {
            .data = &server,
            .authorized_client = private_shell_client,
            .state_changed = form_factor_state_changed,
            .override_changed = form_factor_override_changed,
        };
        server.form_factor = form_factor_create(server.display, &form_factor_host);
        if (!server.form_factor) {
            goto cleanup;
        }
        form_factor_load_override(server.form_factor, saved_tablet_mode_override());
        const struct auto_rotate_callbacks rotate_callbacks = {.data = &server, .changed = sensor_orientation_changed};
        load_auto_rotate_policies(&server);
        server.auto_rotate = auto_rotate_create(wl_display_get_event_loop(server.display), &rotate_callbacks);
        // Optional, like the shortcut service: no bus or a taken name means no facade.
        const struct kwin_facade_callbacks facade_callbacks = {
            .data = &server,
            .active_output_name = facade_active_output_name,
            .tablet_mode_available = facade_tablet_mode_available,
            .tablet_mode = facade_tablet_mode,
            .showing_desktop = facade_showing_desktop,
            .set_showing_desktop = facade_set_showing_desktop,
            .nightlight_status = facade_nightlight_status,
            .nightlight_inhibit_changed = facade_nightlight_inhibit_changed,
            .nightlight_preview = facade_nightlight_preview,
            .nightlight_schedule = facade_nightlight_schedule,
            .open_settings = facade_open_settings,
            .displays_authorized = facade_displays_authorized,
            .displays_foreach = facade_displays_foreach,
            .caller_rules_foreach = facade_caller_rules_foreach,
            .caller_rules_revoke = facade_caller_rules_revoke,
            .displays_apply = facade_displays_apply,
            .displays_capture = facade_displays_capture,
            .display_lid_disabled = facade_display_lid_disabled,
            .reconfigure = facade_reconfigure,
            .virtual_desktops = server.desktops_dbus,
            .bus_attached = facade_bus_attached,
        };
        server.kwin_facade = kwin_facade_create(wl_display_get_event_loop(server.display), &facade_callbacks);
        if (server.kwin_facade) {
            const struct kwin_effects_provider effects_provider = {
                .data = &server,
                .list = effects_provider_list,
                .is_loaded = effects_provider_is_loaded,
                .load = effects_provider_load,
                .unload = effects_provider_unload,
                .reconfigure = effects_provider_reconfigure,
            };
            kwin_effects_dbus_set_provider(&effects_provider);
            const char *screenshot_helper = access("/usr/libexec/mytop-screenshot", X_OK) == 0
                ? "/usr/libexec/mytop-screenshot" : server.screenshot_tool;
            const struct kwin_screenshot_host screenshot_host = {
                .data = &server,
                .display = server.display,
                .renderer = server.renderer,
                .allocator = server.allocator,
                .helper = screenshot_helper,
                .locked = screenshot_locked,
                .screens = screenshot_screens,
                .active_screen = screenshot_active_screen,
                .active_window = screenshot_active_window,
                .window_for_surface = screenshot_window_for_surface,
                .pick_begin = screenshot_pick_begin,
                .pick_cancel = screenshot_pick_cancel,
            };
            server.kwin_screenshot = kwin_screenshot_create(&screenshot_host);
        }
        nightlight_reload(&server);
        window_policy_reload(&server);
        server.nightlight_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server.display), nightlight_tick, &server);
        if (server.nightlight_timer) {
            wl_event_source_timer_update(server.nightlight_timer, 1000);
        }
        if (server.private_desktop_session) {
            server.battery_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server.display), battery_tick, &server);
            if (server.battery_timer) {
                wl_event_source_timer_update(server.battery_timer, 45000);
            }
        }
        // Also optional: apps inhibit the screensaver here while a video plays.
        server.last_activity_ms = activity_clock_ms();
        const struct screensaver_host_callbacks screensaver_callbacks = {
            .data = &server,
            .inhibit_changed = screensaver_inhibit_changed,
            .lock = screensaver_lock,
            .activity = screensaver_activity,
            .idle_ms = screensaver_idle_ms,
        };
        server.screensaver = screensaver_host_create(wl_display_get_event_loop(server.display),
            &screensaver_callbacks);
        // Optional too: org.kde.keyboard for the layout widget, and rereading kxkbrc when Settings saves it.
        const struct kde_keyboard_dbus_callbacks kde_keyboard_callbacks = {.data = &server,
            .config_changed = keyboard_config_changed};
        server.kde_keyboard = kde_keyboard_dbus_create(wl_display_get_event_loop(server.display),
            server.keyboard_layouts, &kde_keyboard_callbacks);
    }
    for (size_t i = 0; i < server.share_count; i++) {
        struct window_share *share = &server.shares[i];
        share->server = &server;
        share->capture = window_capture_create(server.display, capture_ended, &share_control_ops, share);
        if (!share->capture) {
            goto cleanup;
        }
    }
#if WLR_HAS_XWAYLAND
    if (server.enable_xwayland) {
        server.xwayland = wlr_xwayland_create(server.display, compositor, true);
        if (!server.xwayland) {
            wlr_log(WLR_ERROR, "Could not initialize XWayland");
            if (server.require_xwayland) {
                goto cleanup;
            }
        } else {
            server.x11_display = server.xwayland->display_name;
            wlr_xwayland_set_seat(server.xwayland, server.seat);
            cursor_theme_set_xwayland_cursor(server.cursor_theme, server.xwayland);
            listen_wayland(&server.xwayland->events.new_surface, &server.new_xwayland_surface, new_xwayland_surface);
        }
    }
#endif
    if (server.hosted_headless) {
        server.host_screencopy = wlr_screencopy_manager_v1_create(server.display);
        server.host_pointer = wlr_virtual_pointer_manager_v1_create(server.display);
        server.host_keyboard = wlr_virtual_keyboard_manager_v1_create(server.display);
        server.taskbar = wlr_foreign_toplevel_manager_v1_create(server.display);
        struct wlr_ext_data_control_manager_v1 *host_data_control =
            wlr_ext_data_control_manager_v1_create(server.display, 1);
        server.host_outputs = wl_global_create(server.display, &mytop_host_outputs_v1_interface,
            1, &server, bind_host_outputs);
        if (!server.host_screencopy || !server.host_pointer || !server.host_keyboard ||
            !server.taskbar || !host_data_control || !server.host_outputs) goto cleanup;
        server.ext_data_control_global = host_data_control->global;
        listen_wayland(&server.host_pointer->events.new_virtual_pointer, &server.new_host_pointer, new_host_pointer);
        listen_wayland(&server.host_keyboard->events.new_virtual_keyboard, &server.new_host_keyboard, new_host_keyboard);
        struct wl_global *const privileged[] = {server.host_screencopy->global,
            server.host_pointer->global, server.host_keyboard->global,
            server.taskbar->global, server.ext_data_control_global, server.host_outputs};
        const int fd = server.headless_host_fd;
        server.headless_host_fd = -1;
        server.headless_host = headless_host_create(server.display, fd, privileged, sizeof(privileged) / sizeof(privileged[0]),
            headless_host_disconnected, &server);
        if (!server.headless_host) {
            wlr_log(WLR_ERROR, "--headless-host-fd needs a connected Unix stream socket");
            goto cleanup;
        }
    }
    if (server.headless_host || server.output_management || server.lock_manager || server.workspaces || server.taskbar || server.share_count > 0
            || server.portal_copy || server.screenshot_copy || server.x11_display || server.compartment_view_count > 0 || server.compartment_viewer) {
        wl_display_set_global_filter(server.display, filter_global, &server);
    }
    for (size_t i = 0; i < server.compartment_view_count; i++) {
        if (!attach_compartment_view(&server, &server.compartment_views[i])) goto cleanup;
    }

    listen_wayland(&backend->events.new_output, &server.new_output, new_output);
    listen_wayland(&backend->events.new_input, &server.new_input, new_input);
    listen_wayland(&xdg->events.new_toplevel, &server.new_toplevel, new_toplevel);
    server.activation->token_timeout_msec = 5000;
    listen_wayland(&server.activation->events.new_token, &server.new_activation_token, new_activation_token);
    listen_wayland(&server.activation->events.request_activate, &server.request_activation, request_activation);
    listen_wayland(&server.idle_inhibit->events.new_inhibitor, &server.new_idle_inhibitor, new_idle_inhibitor);
    listen_wayland(&decorations->events.new_toplevel_decoration, &server.new_decoration, new_decoration);
    // GTK3 asks for server-side decorations through KDE's older protocol; clients draw their own until the
    // decoration helper has loaded a plug-in.
    server.kde_decorations = wlr_server_decoration_manager_create(server.display);
    if (server.kde_decorations) {
        wlr_server_decoration_manager_set_default_mode(server.kde_decorations,
            WLR_SERVER_DECORATION_MANAGER_MODE_CLIENT);
        listen_wayland(&server.kde_decorations->events.new_decoration, &server.new_kde_decoration,
            new_kde_decoration);
    }
    listen_wayland(&xdg->events.new_popup, &server.new_popup, new_popup);
    listen_wayland(&layer_shell->events.new_surface, &server.new_layer, new_layer);
    listen_wayland(&server.layout->events.change, &server.layout_change, layout_changed);
    server.pointer_constraints = wlr_pointer_constraints_v1_create(server.display);
    if (server.pointer_constraints) {
        listen_wayland(&server.pointer_constraints->events.new_constraint,
            &server.new_pointer_constraint, new_pointer_constraint);
        listen_wayland(&server.seat->pointer_state.events.focus_change,
            &server.constraint_pointer_focus, constraint_pointer_focus_changed);
        listen_wayland(&server.seat->keyboard_state.events.focus_change,
            &server.constraint_keyboard_focus, constraint_keyboard_focus_changed);
    }
    listen_wayland(&server.cursor->events.motion, &server.motion, cursor_motion);
    listen_wayland(&server.cursor->events.motion_absolute, &server.absolute_motion, cursor_absolute_motion);
    listen_wayland(&server.cursor->events.button, &server.button, cursor_button);
    listen_wayland(&server.cursor->events.axis, &server.axis, cursor_axis);
    listen_wayland(&server.cursor->events.frame, &server.frame, cursor_frame);
    server.tablet_manager = wlr_tablet_v2_create(server.display);
    if (!server.tablet_manager) {
        wlr_log(WLR_ERROR, "Could not offer pen tablets to windows");
    }
    server.pointer_gestures = wlr_pointer_gestures_v1_create(server.display);
    if (server.pointer_gestures) {
        listen_wayland(&server.cursor->events.swipe_begin, &server.swipe_begin, gesture_swipe_begin);
        listen_wayland(&server.cursor->events.swipe_update, &server.swipe_update, gesture_swipe_update);
        listen_wayland(&server.cursor->events.swipe_end, &server.swipe_end, gesture_swipe_end);
        listen_wayland(&server.cursor->events.pinch_begin, &server.pinch_begin, gesture_pinch_begin);
        listen_wayland(&server.cursor->events.pinch_update, &server.pinch_update, gesture_pinch_update);
        listen_wayland(&server.cursor->events.pinch_end, &server.pinch_end, gesture_pinch_end);
        listen_wayland(&server.cursor->events.hold_begin, &server.hold_begin, gesture_hold_begin);
        listen_wayland(&server.cursor->events.hold_end, &server.hold_end, gesture_hold_end);
    }
    listen_wayland(&server.seat->events.request_set_cursor, &server.set_cursor, set_cursor);
    listen_wayland(&cursor_shape->events.request_set_shape, &server.set_cursor_shape, set_cursor_shape);
    listen_wayland(&server.seat->events.request_set_selection, &server.set_selection, set_selection);
    listen_wayland(&server.seat->events.request_set_primary_selection, &server.set_primary_selection, set_primary_selection);
    // zwp_text_input_v3 for applications; the on-screen keyboard state follows it.
    server.text_input_manager = wlr_text_input_manager_v3_create(server.display);
    if (!server.text_input_manager) {
        goto cleanup;
    }
    listen_wayland(&server.text_input_manager->events.text_input, &server.new_text_input, new_text_input);
    listen_wayland(&server.seat->keyboard_state.events.focus_change, &server.keyboard_focus_change,
        keyboard_focus_changed);
    listen_wayland(&server.seat->events.request_start_drag, &server.request_start_drag, request_start_drag);
    listen_wayland(&server.seat->events.start_drag, &server.start_drag, start_drag);
    listening = true;
    if (!wl_event_loop_add_signal(loop, SIGINT, stop, server.display)
            || !wl_event_loop_add_signal(loop, SIGTERM, stop, server.display)
            || !wl_event_loop_add_signal(loop, SIGCHLD, reap_children, &server)) {
        goto cleanup;
    }
    if (server.hosted_headless && !wlr_headless_add_output(backend, 1280, 720)) goto cleanup;
    server.display_socket = wl_display_add_socket_auto(server.display);
    if (!server.display_socket || !wlr_backend_start(backend)) {
        goto cleanup;
    }
    if (server.compartment_viewer && !start_compartment_requests(&server)) {
        wlr_log(WLR_ERROR, "Could not start the compartment request socket");
    }
    if (!wl_list_empty(&server.outputs)) {
        wlr_log(WLR_INFO, "Display layout after backend startup:");
        struct output *output;
        wl_list_for_each(output, &server.outputs, link) {
            if (output->handle->enabled) {
                log_output_configuration(&server, output->handle);
            }
        }
    }
    if (direct_session) {
        sleep = server.locker ? sleep_logind_create(loop, direct_session, &server) : NULL;
        if (!sleep) {
            wlr_log(WLR_ERROR, "Mytop suspend delay is unavailable; use the manual locker before sleep");
        }
        if (server.locker) {
            // logind's LockedHint and `loginctl lock-session`, as kscreenlocker does (tracker #1020).
            const struct lock_logind_callbacks lock_logind_callbacks = {.data = &server, .lock = screensaver_lock};
            server.lock_logind = lock_logind_create(loop, server.locked, &lock_logind_callbacks);
        }
    }
    if (server.idle_lock_delay_ms) {
        server.idle_lock_timer = wl_event_loop_add_timer(loop, lock_on_idle, &server);
        if (!server.idle_lock_timer) {
            goto cleanup;
        }
        reset_idle_lock(&server);
    }
    start_input_method(&server);
    touch_edges_reload(&server);
    wlr_log(WLR_INFO, "Mytop compositor listening on %s", server.display_socket);
    printf("WAYLAND_DISPLAY=%s\n", server.display_socket);
    if (server.x11_display) {
        printf("DISPLAY=%s\n", server.x11_display);
    }
    fflush(stdout);
    if (server.activation_environment) {
        server.activation_timer = wl_event_loop_add_timer(loop, finish_activation, &server);
        if (server.activation_timer) {
            if (wl_event_source_timer_update(server.activation_timer, 3000) == 0) {
                start_child(&server, server.activation_environment, ACTIVATION_ENVIRONMENT_CHILD);
            }
            if (!server.activation_pid) {
                wl_event_source_remove(server.activation_timer);
                server.activation_timer = NULL;
            }
        }
    }
    {
        const struct launch_session_host launch_host = {
            .data = &server,
            .loop = wl_display_get_event_loop(server.display),
            .layer = server.layers[DRAG_ICON],
            .feedback = server.activation_feedback,
            .helper_path = LAUNCH_ICON_HELPER,
            .cursor_size = server.cursor_choice.size,
            .pointer = launch_pointer,
            .active_app_id = launch_active_app_id,
            .track_child = launch_track_child,
        };
        // Optional: without it there is simply no launch feedback.
        server.launch = launch_session_create(&launch_host);
    }
    {
        const struct decoration_host decoration_host = {
            .data = &server,
            .loop = wl_display_get_event_loop(server.display),
            .helper_path = DECORATION_HELPER,
            .track_child = launch_track_child,
            .ready_changed = decorations_ready_changed,
            .extents_changed = decoration_window_extents_changed,
            .request = decoration_window_request,
            .begin_grab = decoration_window_begin_grab,
            .cursor_changed = decoration_window_cursor,
            .double_click = decoration_window_double_click,
            .press_command = decoration_window_press_command,
            .tooltip_tree = server.layers[OVERLAY],
            .pointer_place = decoration_pointer_place,
        };
        // Optional: without the helper every client draws its own decorations.
        server.decorations = decoration_manager_create(&decoration_host);
    }
    if (!server.activation_timer && !start_desktop_components(&server)) {
        goto cleanup;
    }
    wl_display_run(server.display);
    status = server.desktop_session_status;

cleanup:
    // Disconnect the trusted host before close_clients_before_exit can send
    // process signals to guest applications on the public socket.
    headless_host_destroy(server.headless_host);
    server.headless_host = NULL;
    if (server.host_outputs) wl_global_destroy(server.host_outputs);
    server.host_outputs = NULL;
    if (server.headless_host_fd >= 0) close(server.headless_host_fd);
    if (server.compartment_requests) wl_event_source_remove(server.compartment_requests);
    for (size_t i = 0; i < MAX_COMPARTMENT_VIEWS; i++) {
        finish_compartment_start(&server.compartment_views[i], "unavailable");
    }
    if (server.compartment_socket >= 0) close(server.compartment_socket);
    server.compartment_socket = -1;
    if (server.compartment_socket_path[0]) unlink(server.compartment_socket_path);
    sleep_logind_destroy(sleep);
    lock_logind_destroy(server.lock_logind);
    server.lock_logind = NULL;
    stop_volume_repeat(&server);
    if (server.audio_timer) {
        wl_event_source_remove(server.audio_timer);
    }
    if (server.activation_timer) {
        wl_event_source_remove(server.activation_timer);
    }
    if (server.switcher_delay) {
        wl_event_source_remove(server.switcher_delay);
        server.switcher_delay = NULL;
    }
    if (server.activation_pid) {
        kill(server.activation_pid, SIGKILL);
    }
    if (server.idle_lock_timer) {
        wl_event_source_remove(server.idle_lock_timer);
        server.idle_lock_timer = NULL;
    }
    if (status != EXIT_SUCCESS && server.desktop_session_status == 0) {
        wlr_log(WLR_ERROR, "Could not start the Mytop Wayland compositor");
    }
    if (listening && status == EXIT_SUCCESS) save_session_for_logout(&server);
    if (listening) close_clients_before_exit(&server);
    struct session_exit_child retiring[MAX_WINDOW_SHARES + MAX_COMPARTMENT_VIEWS + 9] = {
        { server.desktop_session_pid, "Desktop shell" },
        { server.polkit_agent_pid, "Desktop authentication agent" },
        { server.audio_pid, "Audio shortcut" },
        { server.locker_pid, "Session locker" },
        { server.panel_pid, "Desktop panel" },
        { server.notifications_pid, "Notifications daemon" },
        { server.session_menu_pid, "Session menu" },
    };
    size_t retiring_count = 7;
    for (size_t i = 0; i < retiring_count; i++) {
        if (retiring[i].pid > 0) kill(retiring[i].pid, SIGTERM);
    }
    retiring[retiring_count++] = (struct session_exit_child){ server.activation_pid, "Desktop activation helper" };
    retiring[retiring_count++] = (struct session_exit_child){ server.portal_pid, "ScreenCast backend" };
    cancel_touches(&server);
    stop_portal(&server);
    stop_all_shares(&server);
    for (size_t i = 0; i < server.share_count; i++) {
        struct window_share *share = &server.shares[i];
        if (share->stop_timer) {
            wl_event_source_remove(share->stop_timer);
            share->stop_timer = NULL;
        }
        if (share->pid > 0) {
            kill(-share->pid, SIGKILL);
        }
        retiring[retiring_count++] = (struct session_exit_child){ share->pid, "Window sharing client" };
    }
#if WLR_HAS_XWAYLAND
    if (server.xwayland) {
        wl_list_remove(&server.new_xwayland_surface.link);
        wlr_xwayland_destroy(server.xwayland);
        server.xwayland = NULL;
    }
#endif
    for (size_t i = 0; i < MAX_COMPARTMENT_VIEWS; i++) {
        const pid_t pid = server.compartment_views[i].pid;
        if (pid <= 0) continue;
        kill(-pid, SIGKILL);
        retiring[retiring_count++] = (struct session_exit_child){pid, "Compartment viewer"};
    }
    clear_pointer_constraint(&server);
    if (server.pointer_constraints) {
        wl_list_remove(&server.new_pointer_constraint.link);
        wl_list_remove(&server.constraint_pointer_focus.link);
        wl_list_remove(&server.constraint_keyboard_focus.link);
    }
    stop_input_method(&server);
    wl_display_destroy_clients(server.display);
    if (server.new_host_pointer.link.next) wl_list_remove(&server.new_host_pointer.link);
    if (server.new_host_keyboard.link.next) wl_list_remove(&server.new_host_keyboard.link);
    input_method_v1_destroy(server.input_method);
    server.input_method = NULL;
    input_panel_destroy(server.input_panel);
    server.input_panel = NULL;
    for (size_t i = 0; i < server.compartment_view_count; i++) {
        if (server.compartment_views[i].fd >= 0) close(server.compartment_views[i].fd);
    }
    finish_session_children(retiring, retiring_count);
    struct child_process *child, *next;
    wl_list_for_each_safe(child, next, &server.children, link) {
        wl_list_remove(&child->link);
        free(child);
    }
    if (server.lock_manager) {
        wl_list_remove(&server.new_lock.link);
    }
    wl_display_set_global_filter(server.display, NULL, NULL);
    if (server.portal_indicator_manager) {
        wl_global_destroy(server.portal_indicator_manager);
    }
    for (size_t i = 0; i < server.share_count; i++) {
        window_capture_destroy(server.shares[i].capture);
        if (server.shares[i].remote_keyboard_ready) {
            wlr_keyboard_finish(&server.shares[i].remote_keyboard);
        }
    }
    workspace_server_destroy(server.workspaces);
    server.workspaces = NULL;
    if (listening) {
        wl_list_remove(&server.new_output.link);
        wl_list_remove(&server.new_input.link);
        wl_list_remove(&server.new_toplevel.link);
        wl_list_remove(&server.new_activation_token.link);
        wl_list_remove(&server.request_activation.link);
        wl_list_remove(&server.new_idle_inhibitor.link);
        wl_list_remove(&server.new_decoration.link);
        if (server.kde_decorations) {
            wl_list_remove(&server.new_kde_decoration.link);
        }
        wl_list_remove(&server.new_popup.link);
        wl_list_remove(&server.new_layer.link);
        wl_list_remove(&server.layout_change.link);
        wl_list_remove(&server.motion.link);
        wl_list_remove(&server.absolute_motion.link);
        wl_list_remove(&server.button.link);
        wl_list_remove(&server.axis.link);
        wl_list_remove(&server.frame.link);
        if (server.pointer_gestures) {
            wl_list_remove(&server.swipe_begin.link);
            wl_list_remove(&server.swipe_update.link);
            wl_list_remove(&server.swipe_end.link);
            wl_list_remove(&server.pinch_begin.link);
            wl_list_remove(&server.pinch_update.link);
            wl_list_remove(&server.pinch_end.link);
            wl_list_remove(&server.hold_begin.link);
            wl_list_remove(&server.hold_end.link);
        }
        wl_list_remove(&server.set_cursor.link);
        wl_list_remove(&server.set_cursor_shape.link);
        wl_list_remove(&server.set_selection.link);
        wl_list_remove(&server.set_primary_selection.link);
        if (server.text_input_manager) {
            wl_list_remove(&server.new_text_input.link);
            wl_list_remove(&server.keyboard_focus_change.link);
        }
        wl_list_remove(&server.request_start_drag.link);
        wl_list_remove(&server.start_drag.link);
    }
    virtual_keyboard_destroy(server.virtual_keyboard);
    server.virtual_keyboard = NULL;
    if (server.snap_delay_timer) {
        wl_event_source_remove(server.snap_delay_timer);
    }
    if (server.tile_save_timer) {
        save_tile_layouts(&server); // a layout changed in the last two seconds is still saved
        wl_event_source_remove(server.tile_save_timer);
    }
    free(server.tile_layouts);
    server.tile_layouts = NULL;
    if (server.focus_timer) {
        wl_event_source_remove(server.focus_timer);
    }
    kwin_window_info_destroy(server.kwin_window_info);
    server.kwin_window_info = NULL;
    window_rules_free(&server.window_rules);
    if (server.raise_timer) {
        wl_event_source_remove(server.raise_timer);
    }
    if (server.nightlight_timer) {
        wl_event_source_remove(server.nightlight_timer);
    }
    if (server.battery_timer) {
        wl_event_source_remove(server.battery_timer);
    }
    // A pick still up goes quietly; the service then answers its caller Cancelled.
    shot_pick_close(&server, false, false);
    if (server.shot_pick_timer) wl_event_source_remove(server.shot_pick_timer);
    server.shot_pick_timer = NULL;
    private_channel_close(&server);
    kwin_screenshot_destroy(server.kwin_screenshot);
    server.kwin_screenshot = NULL;
    kwin_effects_dbus_set_provider(NULL);
    kwin_facade_destroy(server.kwin_facade);
    server.kwin_facade = NULL;
    kwin_virtual_desktops_destroy(server.desktops_dbus);
    server.desktops_dbus = NULL;
    virtual_desktops_destroy(server.desktops);
    server.desktops = NULL;
    screensaver_host_destroy(server.screensaver);
    server.screensaver = NULL;
    kde_keyboard_dbus_destroy(server.kde_keyboard);
    server.kde_keyboard = NULL;
    // Input devices are destroyed later and still call into the form factor.
    auto_rotate_destroy(server.auto_rotate);
    server.auto_rotate = NULL;
    form_factor_destroy(server.form_factor);
    server.form_factor = NULL;
    // Questions still open are refused, and their bus calls answered, before the services that asked go away.
    if (server.prompt_timer) wl_event_source_remove(server.prompt_timer);
    trusted_prompt_destroy(server.prompt);
    server.prompt = NULL;
    kglobalaccel_host_destroy(server.kglobalaccel);
    caller_rules_free(server.caller_rules);
    server.kglobalaccel = NULL;
    global_shortcuts_destroy(server.global_shortcuts);
    server.global_shortcuts = NULL;
    launch_session_destroy(server.launch);
    decoration_manager_destroy(server.decorations);
    server.launch = NULL;
    activation_feedback_destroy(server.activation_feedback);
    session_management_destroy(server.session_management);
    server.activation_feedback = NULL;
    kde_keystate_destroy(server.keystate);
    server.keystate = NULL;
    plasma_shell_destroy(server.plasma_shell);
    server.plasma_shell = NULL;
    output_management_destroy(server.output_management);
    if (backend) {
        wlr_backend_destroy(backend);
    }
    dpms_destroy(server.dpms);
    server.dpms = NULL;
    output_order_destroy(server.output_order);
    if (server.setups_idle) {
        wl_event_source_remove(server.setups_idle);
        server.setups_idle = NULL;
    }
    setup_store_destroy(server.setups);
    server.setups = NULL;
    output_config_destroy(server.output_config);
    if (server.cursor) {
        wlr_cursor_destroy(server.cursor);
    }
    cursor_theme_unwatch(server.cursor_theme_watch);
    server.cursor_theme_watch = NULL;
    xwayland_settings_unwatch(server.xwayland_settings_watch);
    server.xwayland_settings_watch = NULL;
    xwayland_listen_destroy(server.xwayland_listen);
    server.xwayland_listen = NULL;
    if (server.cursor_theme) {
        wlr_xcursor_manager_destroy(server.cursor_theme);
    }
    blur_manager_destroy(server.blur);
    server.blur = NULL;
    a11y_render_destroy(server.a11y_render);
    server.a11y_render = NULL;
    effects_scene_destroy(server.effects);
    server.effects = NULL;
    overview_destroy(server.overview);
    server.overview = NULL;
    if (server.scene) {
        wlr_scene_node_destroy(&server.scene->tree.node);
    }
    if (server.layout) {
        wlr_output_layout_destroy(server.layout);
    }
    if (server.allocator) {
        wlr_allocator_destroy(server.allocator);
    }
    if (server.renderer) {
        wlr_renderer_destroy(server.renderer);
    }
    wl_display_destroy(server.display);
    kwin_input_devices_destroy(server.input_devices);
    keyboard_layouts_destroy(server.keyboard_layouts);
    keyboard_a11y_destroy(server.keyboard_a11y);
    return status;
}
