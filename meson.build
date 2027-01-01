project('mytop-compositor', 'c', default_options: ['c_std=c11', 'warning_level=2'])

wayland_server = dependency('wayland-server')
wayland_protocols = dependency('wayland-protocols', version: '>=1.39')
wlroots = dependency('wlroots-0.19', version: ['>=0.19.0', '<0.20.0'], static: get_option('wlroots_static'))
xkbcommon = dependency('xkbcommon')
libdrm = dependency('libdrm')
pixman = dependency('pixman-1')
pangocairo = dependency('pangocairo')
wayland_client = dependency('wayland-client')
systemd = dependency('libsystemd', required: false)
libinput = dependency('libinput', required: false)
scanner = find_program('wayland-scanner')
cc = meson.get_compiler('c')

xdg_shell_header = custom_target(
  'xdg-shell-header',
  input: wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'stable/xdg-shell/xdg-shell.xml',
  output: 'xdg-shell-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

cursor_shape_header = custom_target(
  'cursor-shape-header',
  input: wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'staging/cursor-shape/cursor-shape-v1.xml',
  output: 'cursor-shape-v1-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

pointer_constraints_header = custom_target(
  'pointer-constraints-header',
  input: wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'unstable/pointer-constraints/pointer-constraints-unstable-v1.xml',
  output: 'pointer-constraints-unstable-v1-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

# wlroots' wlr_tablet_v2.h includes the tablet-v2 server header, which wlroots keeps private (pens,
# tracker #1017 K15). tablet-v2 moved from unstable/ to stable/ in wayland-protocols.
tablet_v2_xml = wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'stable/tablet/tablet-v2.xml'
if not import('fs').exists(tablet_v2_xml)
  tablet_v2_xml = wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'unstable/tablet/tablet-unstable-v2.xml'
endif
tablet_v2_header = custom_target(
  'tablet-v2-header',
  input: tablet_v2_xml,
  output: 'tablet-v2-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

protocol_headers = [xdg_shell_header, cursor_shape_header, pointer_constraints_header, tablet_v2_header]
if not cc.has_header('wlr-layer-shell-unstable-v1-protocol.h', dependencies: [wlroots, wayland_server])
  wlroots_source_dir = get_option('wlroots_source_dir')
  if wlroots_source_dir != ''
    layer_shell_xml = wlroots_source_dir / 'protocol/wlr-layer-shell-unstable-v1.xml'
  else
    wlr_protocols = dependency('wlr-protocols', required: false)
    if not wlr_protocols.found()
      error('Install wlr-protocols or set -Dwlroots_source_dir to the matching wlroots checkout')
    endif
    layer_shell_xml = wlr_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'unstable/wlr-layer-shell-unstable-v1.xml'
  endif
  protocol_headers += [custom_target(
    'layer-shell-header',
    input: layer_shell_xml,
    output: 'wlr-layer-shell-unstable-v1-protocol.h',
    command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  )]
endif

workspace_xml = wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'staging/ext-workspace/ext-workspace-v1.xml'
workspace_header = custom_target(
  'workspace-header',
  input: workspace_xml,
  output: 'ext-workspace-v1-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
workspace_code = custom_target(
  'workspace-code',
  input: workspace_xml,
  output: 'ext-workspace-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

protocol_dir = wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'staging'
capture_xml = protocol_dir / 'ext-image-capture-source/ext-image-capture-source-v1.xml'
capture_header = custom_target(
  'capture-source-header',
  input: capture_xml,
  output: 'ext-image-capture-source-v1-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
capture_code = custom_target(
  'capture-source-code',
  input: capture_xml,
  output: 'ext-image-capture-source-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
capture_copy_header = custom_target(
  'capture-copy-header',
  input: protocol_dir / 'ext-image-copy-capture/ext-image-copy-capture-v1.xml',
  output: 'ext-image-copy-capture-v1-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
foreign_toplevel_code = custom_target(
  'capture-foreign-toplevel-code',
  input: protocol_dir / 'ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml',
  output: 'ext-foreign-toplevel-list-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
portal_indicator_xml = 'mytop-portal-capture-indicator-v1.xml'
portal_indicator_header = custom_target(
  'portal-indicator-header',
  input: portal_indicator_xml,
  output: 'mytop-portal-capture-indicator-v1-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
portal_indicator_code = custom_target(
  'portal-indicator-code',
  input: portal_indicator_xml,
  output: 'mytop-portal-capture-indicator-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

output_order_xml = files('protocols/kde-output-order-v1.xml')
output_order_header = custom_target(
  'output-order-header',
  input: output_order_xml,
  output: 'kde-output-order-v1-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
output_order_code = custom_target(
  'output-order-code',
  input: output_order_xml,
  output: 'kde-output-order-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

dpms_xml = files('protocols/dpms.xml')
dpms_header = custom_target(
  'dpms-header',
  input: dpms_xml,
  output: 'dpms-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
dpms_client_header = custom_target(
  'dpms-client-header',
  input: dpms_xml,
  output: 'dpms-client-protocol.h',
  command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
dpms_code = custom_target(
  'dpms-code',
  input: dpms_xml,
  output: 'dpms-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

kde_output_device_xml = files('protocols/kde-output-device-v2.xml')
kde_output_management_xml = files('protocols/kde-output-management-v2.xml')
kde_output_server_headers = []
kde_output_client_headers = []
kde_output_code = []
foreach protocol : [['device', kde_output_device_xml], ['management', kde_output_management_xml]]
  kde_output_server_headers += custom_target(
    'kde-output-' + protocol[0] + '-server-header',
    input: protocol[1],
    output: 'kde-output-' + protocol[0] + '-v2-server-protocol.h',
    command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  )
  kde_output_client_headers += custom_target(
    'kde-output-' + protocol[0] + '-client-header',
    input: protocol[1],
    output: 'kde-output-' + protocol[0] + '-v2-client-protocol.h',
    command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  kde_output_code += custom_target(
    'kde-output-' + protocol[0] + '-code',
    input: protocol[1],
    output: 'kde-output-' + protocol[0] + '-v2-protocol.c',
    command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  )
endforeach

shell_lock_header = custom_target(
  'shell-lock-header',
  input: 'mytop-shell-lock-v1.xml',
  output: 'mytop-shell-lock-v1-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
shell_lock_code = custom_target(
  'shell-lock-code',
  input: 'mytop-shell-lock-v1.xml',
  output: 'mytop-shell-lock-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# Private Mytop protocols for the session services. Each has server and client
# headers (the tests are clients) and the shared glue code.
private_server_headers = []
private_client_headers = []
private_code = []
foreach name : ['mytop-global-shortcuts-v1', 'mytop-form-factor-v1',
                'mytop-virtual-keyboard-v1', 'mytop-window-control-v1']
  private_server_headers += custom_target(
    name + '-server-header',
    input: name + '.xml',
    output: name + '-server-protocol.h',
    command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  )
  private_client_headers += custom_target(
    name + '-client-header',
    input: name + '.xml',
    output: name + '-client-protocol.h',
    command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  private_code += custom_target(
    name + '-code',
    input: name + '.xml',
    output: name + '-protocol.c',
    command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  )
endforeach

# zwp_input_method_v1 and zwp_input_panel_v1 come from wayland-protocols.
input_method_xml = wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'unstable/input-method/input-method-unstable-v1.xml'
input_method_server_header = custom_target(
  'input-method-server-header',
  input: input_method_xml,
  output: 'input-method-unstable-v1-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
input_method_client_header = custom_target(
  'input-method-client-header',
  input: input_method_xml,
  output: 'input-method-unstable-v1-client-protocol.h',
  command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
input_method_code = custom_target(
  'input-method-code',
  input: input_method_xml,
  output: 'input-method-unstable-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

plasma_shell_xml = files('protocols/plasma-shell.xml')
plasma_shell_header = custom_target(
  'plasma-shell-server-header',
  input: plasma_shell_xml,
  output: 'plasma-shell-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
plasma_shell_client_header = custom_target(
  'plasma-shell-client-header',
  input: plasma_shell_xml,
  output: 'plasma-shell-client-protocol.h',
  command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
plasma_shell_code = custom_target(
  'plasma-shell-code',
  input: plasma_shell_xml,
  output: 'plasma-shell-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# KDE's activation feedback (two interfaces of plasma-window-management.xml), for the shell's task manager.
activation_feedback_xml = files('protocols/plasma-activation-feedback.xml')
activation_feedback_header = custom_target(
  'plasma-activation-feedback-server-header',
  input: activation_feedback_xml,
  output: 'plasma-activation-feedback-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
activation_feedback_client_header = custom_target(
  'plasma-activation-feedback-client-header',
  input: activation_feedback_xml,
  output: 'plasma-activation-feedback-client-protocol.h',
  command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
activation_feedback_code = custom_target(
  'plasma-activation-feedback-code',
  input: activation_feedback_xml,
  output: 'plasma-activation-feedback-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
keystate_xml = files('protocols/keystate.xml')
keystate_header = custom_target('keystate-server-header', input: keystate_xml,
  output: 'keystate-server-protocol.h', command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'])
keystate_client_header = custom_target('keystate-client-header', input: keystate_xml,
  output: 'keystate-client-protocol.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
keystate_code = custom_target('keystate-code', input: keystate_xml,
  output: 'keystate-protocol.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
# Session restore (tracker #1017, K22): xdg-session-management-v1 from wayland-protocols (1.49 and later,
# the version KWin 6.8 builds against). Its code names xdg_toplevel, so xdg-shell's interface code is
# generated here too; wlroots keeps its own copy private. Other modules may reuse xdg_shell_code.
session_management_xml = protocol_dir / 'xdg-session-management/xdg-session-management-v1.xml'
if not import('fs').exists(session_management_xml)
  error('wayland-protocols 1.49 or later is needed for xdg-session-management-v1 (session restore)')
endif
session_management_header = custom_target(
  'xdg-session-management-header',
  input: session_management_xml,
  output: 'xdg-session-management-v1-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
session_management_code = custom_target(
  'xdg-session-management-code',
  input: session_management_xml,
  output: 'xdg-session-management-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
xdg_shell_code = custom_target(
  'xdg-shell-code',
  input: wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'stable/xdg-shell/xdg-shell.xml',
  output: 'xdg-shell-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
session_restore_sources = ['session_restore.c', 'session_management.c', session_management_header,
  session_management_code, xdg_shell_code]

libm = cc.find_library('m', required: false)
# KDE's blur and background contrast protocols (plasma-wayland-protocols), for piece F's blur.
effects_protocol_sources = []
foreach name : ['kde-blur', 'kde-contrast']
  effects_protocol_sources += custom_target(
    name + '-server-header',
    input: files('protocols/' + name + '.xml'),
    output: name + '-server-protocol.h',
    command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  )
  effects_protocol_sources += custom_target(
    name + '-code',
    input: files('protocols/' + name + '.xml'),
    output: name + '-protocol.c',
    command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  )
endforeach
host_outputs_header = custom_target(
  'host-outputs-header',
  input: files('protocols/mytop-host-outputs-v1.xml'),
  output: 'mytop-host-outputs-v1-server-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
host_outputs_code = custom_target(
  'host-outputs-code',
  input: files('protocols/mytop-host-outputs-v1.xml'),
  output: 'mytop-host-outputs-v1-protocol.c',
  command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
# The accessibility pass (zoom, invert, colour correction) draws with GLES through wlroots' GLES2 renderer.
egl = dependency('egl', required: false)
glesv2 = dependency('glesv2', required: false)
gles_args = egl.found() and glesv2.found() ? ['-DMYTOP_HAVE_GLES'] : []
launch_icon_helper_path = get_option('prefix') / get_option('libexecdir') / 'rainbow-launch-icon'
decoration_helper_path = get_option('prefix') / get_option('libexecdir') / 'rainbow-decoration'

# Window policy (tracker #1017, piece E): quick tiles, window behaviour, screen edges, window rules, window menu.
window_policy_sources = files('tiling.c', 'window_options.c', 'screen_edges.c', 'window_rules.c', 'window_menu.c', 'kwin_window_info.c',
  'window_desktops.c', 'custom_tiles.c', 'json_reader.c',
  'tile_editor.c')

executable(
  'mytop-compositor',
  ['main.c', 'headless_host.c', 'caller_identity.c', 'caller_rules.c', 'trusted_prompt.c', 'window_switcher.c', 'window_thumbnails.c', 'overview.c', 'overview_layout.c', 'direct_logind.c', 'sleep_logind.c', 'session_process.c', 'private_reconnect.c', 'workspace_server.c',
   'virtual_desktops.c', 'kwin_virtual_desktops.c',
   'window_capture.c', 'output_config.c', 'input_config.c', 'dpms.c', dpms_header, dpms_code, 'output_order.c', 'output_management.c', 'plasma_shell.c',
   plasma_shell_header, plasma_shell_code,
   'activation_feedback.c', 'launch_feedback.c', 'launch_session.c', activation_feedback_header, activation_feedback_code,
   'keyboard_layouts.c', 'kde_keyboard_dbus.c', 'kde_keystate.c', keystate_header, keystate_code, 'keyboard_a11y.c',
   'decoration.c',
   'global_shortcuts.c', 'kglobalaccel_host.c', 'kwin_facade.c', 'form_factor.c', 'auto_rotate.c', 'input_transform.c', 'kconfig_file.c', 'nightlight.c', 'battery_guard.c', 'output_setups.c', 'screensaver_host.c', 'virtual_keyboard.c',
   'lock_logind.c',
   'kwin_input_devices.c',
   'screenshot_policy.c', 'screenshot_pick.c', 'kwin_screenshot.c', 'kwin_effects_dbus.c', 'kwin_compositor_dbus.c', 'kwin_session_dbus.c',
   'input_method_launch.c',
   'input_method_v1.c', 'input_panel.c', input_method_server_header, input_method_code,
   'kwin_virtual_keyboard_dbus.c',
   'touch_edges.c',
   'cursor_theme.c', 'cursor_theme_runtime.c', 'xwayland_settings.c', 'xwayland_listen.c',
   'touch_swipe.c',
   'keyboard_avoid.c',
   'input_panel_place.c',
   'input_method_preedit.c',
   'effects.c', 'effects_scene.c', 'a11y_effects.c', 'a11y_render.c', 'effects_gl.c', 'blur.c',
   effects_protocol_sources, host_outputs_header, host_outputs_code,
   workspace_header, workspace_code, capture_header, capture_code, capture_copy_header,
   foreign_toplevel_code, output_order_header, output_order_code,
   portal_indicator_header, portal_indicator_code, shell_lock_header, shell_lock_code] + protocol_headers
   + window_policy_sources
   + kde_output_server_headers + kde_output_code + private_server_headers + private_code
   + session_restore_sources,
  dependencies: [wayland_server, wlroots, xkbcommon, libdrm, pixman, pangocairo, systemd, libinput, libm, egl, glesv2],
  c_args: gles_args + ['-DWLR_USE_UNSTABLE', '-D_POSIX_C_SOURCE=200809L',
    '-DLAUNCH_ICON_HELPER="' + launch_icon_helper_path + '"',
    '-DDECORATION_HELPER="' + decoration_helper_path + '"'] + (systemd.found() ? ['-DMYTOP_HAVE_LOGIND'] : [])
    + (libinput.found() ? ['-DMYTOP_HAVE_LIBINPUT'] : []),
  install: true,
)


# The Print key helper: a Wayland client that saves one display as a PNG.
screenshot_client_headers = []
foreach spec : [
  ['ext-image-capture-source-v1', protocol_dir / 'ext-image-capture-source/ext-image-capture-source-v1.xml'],
  ['ext-image-copy-capture-v1', protocol_dir / 'ext-image-copy-capture/ext-image-copy-capture-v1.xml'],
  ['ext-foreign-toplevel-list-v1', protocol_dir / 'ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml'],
]
  screenshot_client_headers += custom_target(
    spec[0] + '-client-header',
    input: spec[1],
    output: spec[0] + '-client-protocol.h',
    command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  screenshot_client_headers += custom_target(
    spec[0] + '-client-code',
    input: spec[1],
    output: spec[0] + '-client-protocol.c',
    command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  )
endforeach
# Asks the compositor for a fresh private connection for a restarted shell (tracker #1031, #1040).
private_connect = executable(
  'mytop-private-connect',
  ['tools/mytop-private-connect.c', 'private_reconnect.c'],
  include_directories: include_directories('.'),
  install: true,
  install_dir: get_option('libexecdir'),
)

cairo_dep = dependency('cairo')
executable(
  'mytop-screenshot',
  ['tools/mytop-screenshot.c'] + screenshot_client_headers,
  dependencies: [wayland_client, cairo_dep, libm],
  install: true,
  install_dir: get_option('libexecdir'),
)

# Launch feedback's icon helper (Qt: KDE's icon theme, outside the compositor). Optional: without it the
# compositor still tells the task manager, but draws no icon by the pointer.
qt6_gui = dependency('Qt6Gui', required: get_option('launch_icon_helper'))
if qt6_gui.found() and add_languages('cpp', native: false, required: get_option('launch_icon_helper'))
  executable(
    'rainbow-launch-icon',
    ['tools/rainbow-launch-icon.cpp'],
    dependencies: [qt6_gui],
    override_options: ['cpp_std=c++17'],
    cpp_args: ['-fPIC'],
    install: true,
    install_dir: get_option('libexecdir'),
  )
endif

# Server-side decorations' helper (tracker #1017 K21): runs KDE's decoration plug-ins (KDecoration: Breeze,
# Aurorae) outside the compositor. Optional: without it every client draws its own decorations.
decoration_helper_option = get_option('decoration_helper')
kdecoration_dep = dependency('KDecoration3', method: 'cmake',
  modules: ['KDecoration3::KDecoration', 'KDecoration3::KDecoration3Private'], required: decoration_helper_option)
kf6_coreaddons_dep = dependency('KF6CoreAddons', method: 'cmake', modules: ['KF6::CoreAddons'],
  required: decoration_helper_option)
kf6_config_dep = dependency('KF6Config', method: 'cmake', modules: ['KF6::ConfigCore', 'KF6::ConfigGui'],
  required: decoration_helper_option)
kf6_colorscheme_dep = dependency('KF6ColorScheme', method: 'cmake', modules: ['KF6::ColorScheme'],
  required: decoration_helper_option)
qt6_decoration_deps = dependency('Qt6Gui', required: decoration_helper_option)
if kdecoration_dep.found() and kf6_coreaddons_dep.found() and kf6_config_dep.found() and kf6_colorscheme_dep.found() \
    and qt6_decoration_deps.found() and add_languages('cpp', native: false, required: decoration_helper_option)
  executable(
    'rainbow-decoration',
    ['tools/rainbow-decoration.cpp'],
    dependencies: [qt6_decoration_deps, dependency('Qt6Core'), kdecoration_dep, kf6_coreaddons_dep,
      kf6_config_dep, kf6_colorscheme_dep],
    include_directories: include_directories('.'),
    override_options: ['cpp_std=c++20'],
    cpp_args: ['-fPIC'],
    install: true,
    install_dir: get_option('libexecdir'),
  )
endif

# Protocol tests on wlroots' headless backend. Run with `meson test`.
test_c_args = ['-DWLR_USE_UNSTABLE', '-D_POSIX_C_SOURCE=200809L']
window_switcher_test = executable(
  'test-window-switcher',
  ['tests/test_window_switcher.c', 'window_switcher.c', 'window_thumbnails.c', 'kconfig_file.c'],
  dependencies: [wayland_server, wlroots, libdrm, pangocairo, libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('window-switcher-model-and-rendering', window_switcher_test, timeout: 30)
window_thumbnails_test = executable(
  'test-window-thumbnails',
  ['tests/test_window_thumbnails.c', 'window_thumbnails.c'],
  dependencies: [wayland_server, wlroots, libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('window-thumbnails-geometry', window_thumbnails_test, timeout: 30)
overview_layout_test = executable(
  'test-overview-layout',
  ['tests/test_overview_layout.c', 'overview_layout.c'],
  dependencies: [libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('overview-expo-layout', overview_layout_test, timeout: 30)
overview_test = executable(
  'test-overview',
  ['tests/test_overview.c', 'overview.c', 'overview_layout.c', 'window_switcher.c', 'window_thumbnails.c',
   'kconfig_file.c'],
  dependencies: [wayland_server, wlroots, libdrm, pangocairo, xkbcommon, libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('overview-modes-and-input', overview_test, timeout: 30)
plasma_shell_test = executable(
  'test-plasma-shell',
  ['tests/test_plasma_shell.c', 'plasma_shell.c', plasma_shell_header, plasma_shell_client_header, plasma_shell_code],
  dependencies: [wayland_server, wayland_client, wlroots],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('plasma-shell', plasma_shell_test, timeout: 30)

output_management_test = executable(
  'test-output-management',
  ['tests/test_output_management.c', 'output_management.c']
    + kde_output_server_headers + kde_output_client_headers + kde_output_code,
  dependencies: [wayland_server, wayland_client, wlroots],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test(
  'output-management',
  output_management_test,
  env: {'WLR_BACKENDS': 'headless', 'WLR_RENDERER': 'pixman', 'WLR_RENDERER_ALLOW_SOFTWARE': '1'},
  timeout: 60,
)

global_shortcuts_test = executable(
  'test-global-shortcuts',
  ['tests/test_global_shortcuts.c', 'global_shortcuts.c'] + private_server_headers
    + private_client_headers + private_code,
  dependencies: [wayland_server, wayland_client],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('global-shortcuts', global_shortcuts_test, timeout: 60)

form_factor_test = executable(
  'test-form-factor',
  ['tests/test_form_factor.c', 'form_factor.c'] + private_server_headers
    + private_client_headers + private_code,
  dependencies: [wayland_server, wayland_client],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('form-factor', form_factor_test, timeout: 60)

virtual_keyboard_test = executable(
  'test-virtual-keyboard',
  ['tests/test_virtual_keyboard.c', 'virtual_keyboard.c'] + private_server_headers
    + private_client_headers + private_code,
  dependencies: [wayland_server, wayland_client],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('virtual-keyboard', virtual_keyboard_test, timeout: 60)

if systemd.found()
  kglobalaccel_host_test = executable(
    'test-kglobalaccel-host',
    ['tests/test_kglobalaccel_host.c', 'kglobalaccel_host.c', 'caller_identity.c'],
    dependencies: [wayland_server, wlroots, systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kglobalaccel-host', kglobalaccel_host_test, timeout: 60)
endif

caller_identity_test = executable(
  'test-caller-identity',
  ['tests/test_caller_identity.c', 'caller_identity.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('caller-identity', caller_identity_test, timeout: 30)

caller_rules_test = executable(
  'test-caller-rules',
  ['tests/test_caller_rules.c', 'caller_rules.c', 'caller_identity.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('caller-rules', caller_rules_test, timeout: 30)
trusted_prompt_test = executable(
  'test-trusted-prompt',
  ['tests/test_trusted_prompt.c', 'trusted_prompt.c', 'caller_rules.c', 'caller_identity.c'],
  dependencies: [wayland_server, wlroots, libdrm, pangocairo],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('trusted-prompt', trusted_prompt_test, timeout: 30)

if systemd.found()
  kwin_facade_test = executable(
    'test-kwin-facade',
    ['tests/test_kwin_facade.c', 'kwin_facade.c', 'caller_identity.c', 'kwin_virtual_desktops.c', 'virtual_desktops.c', 'kconfig_file.c'],
    dependencies: [wayland_server, wlroots, systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kwin-facade', kwin_facade_test, timeout: 60)
endif

if systemd.found()
  kwin_input_devices_test = executable(
    'test-kwin-input-devices',
    ['tests/test_kwin_input_devices.c', 'kwin_input_devices.c', 'kconfig_file.c', 'input_config.c', 'output_config.c',
     'output_setups.c', 'caller_identity.c'],
    dependencies: [wlroots, systemd, libm],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kwin-input-devices', kwin_input_devices_test, timeout: 60)
endif

input_method_test = executable(
  'test-input-method-v1',
  ['tests/test_input_method_v1.c', 'input_method_v1.c', input_method_server_header,
   input_method_client_header, input_method_code],
  dependencies: [wayland_server, wayland_client],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('input-method-v1', input_method_test, timeout: 60)

input_config_test = executable(
  'test-input-config',
  ['tests/test_input_config.c', 'input_config.c', 'output_config.c', 'output_setups.c'],
  dependencies: [wlroots, cc.find_library('m', required: false)],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('input-config', input_config_test, timeout: 30)

dpms_test = executable(
  'test-dpms',
  ['tests/test_dpms.c', 'dpms.c', dpms_header, dpms_client_header, dpms_code],
  dependencies: [wayland_server, wayland_client],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('dpms', dpms_test, timeout: 30)

keyboard_layouts_test = executable(
  'test-keyboard-layouts',
  ['tests/test_keyboard_layouts.c', 'keyboard_layouts.c', 'kconfig_file.c'],
  dependencies: [xkbcommon],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('keyboard-layouts', keyboard_layouts_test, timeout: 30)
if systemd.found()
  kde_keyboard_dbus_test = executable(
    'test-kde-keyboard-dbus',
    ['tests/test_kde_keyboard_dbus.c', 'kde_keyboard_dbus.c', 'keyboard_layouts.c', 'kconfig_file.c'],
    dependencies: [wayland_server, wlroots, xkbcommon, systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kde-keyboard-dbus', kde_keyboard_dbus_test, timeout: 60)
endif
kde_keystate_test = executable(
  'test-kde-keystate',
  ['tests/test_kde_keystate.c', 'kde_keystate.c', keystate_header, keystate_client_header, keystate_code],
  dependencies: [wayland_server, wayland_client, xkbcommon],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('kde-keystate', kde_keystate_test, timeout: 30)
keyboard_a11y_test = executable(
  'test-keyboard-a11y',
  ['tests/test_keyboard_a11y.c', 'keyboard_a11y.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('keyboard-a11y', keyboard_a11y_test, timeout: 30)

nightlight_test = executable(
  'test-nightlight',
  ['tests/test_nightlight.c', 'nightlight.c'],
  c_args: test_c_args,
  dependencies: [cc.find_library('m', required: false)],
  include_directories: include_directories('.'),
)
test('nightlight', nightlight_test, timeout: 30)

battery_guard_test = executable(
  'test-battery-guard',
  ['tests/test_battery_guard.c', 'battery_guard.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('battery-guard', battery_guard_test, timeout: 30)

output_setups_test = executable(
  'test-output-setups',
  ['tests/test_output_setups.c', 'output_setups.c'],
  c_args: test_c_args,
  dependencies: [cc.find_library('m', required: false)],
  include_directories: include_directories('.'),
)
test('output-setups', output_setups_test, timeout: 30)

auto_rotate_test = executable(
  'test-auto-rotate',
  ['tests/test_auto_rotate.c', 'auto_rotate.c'],
  dependencies: [wayland_server],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('auto-rotate', auto_rotate_test, timeout: 30)

input_transform_test = executable(
  'test-input-transform',
  ['tests/test_input_transform.c', 'input_transform.c'],
  dependencies: [wayland_server, libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('input-transform', input_transform_test, timeout: 30)

kconfig_file_test = executable(
  'test-kconfig-file',
  ['tests/test_kconfig_file.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('kconfig-file', kconfig_file_test, timeout: 30)

# Virtual desktops (tracker #1017, K7): the desktop list, the panel's ext-workspace view of it, and
# KWin's /VirtualDesktopManager on D-Bus.
virtual_desktops_test = executable(
  'test-virtual-desktops',
  ['tests/test_virtual_desktops.c', 'virtual_desktops.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('virtual-desktops', virtual_desktops_test, timeout: 30)

workspace_client_header = custom_target(
  'workspace-client-header',
  input: workspace_xml,
  output: 'ext-workspace-v1-client-protocol.h',
  command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
workspace_server_test = executable(
  'test-workspace-server',
  ['tests/test_workspace_server.c', 'workspace_server.c', 'virtual_desktops.c', 'kconfig_file.c',
   workspace_header, workspace_client_header, workspace_code],
  dependencies: [wayland_server, wayland_client, wlroots],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('workspace-server', workspace_server_test, timeout: 30)

if systemd.found()
  kwin_virtual_desktops_test = executable(
    'test-kwin-virtual-desktops',
    ['tests/test_kwin_virtual_desktops.c', 'kwin_virtual_desktops.c', 'virtual_desktops.c', 'kconfig_file.c'],
    dependencies: [wlroots, systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kwin-virtual-desktops', kwin_virtual_desktops_test, timeout: 60)
endif

input_method_launch_test = executable(
  'test-input-method-launch',
  ['tests/test_input_method_launch.c', 'input_method_launch.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('input-method-launch', input_method_launch_test, timeout: 30)

input_panel_test = executable(
  'test-input-panel',
  ['tests/test_input_panel.c', 'input_panel.c', input_method_server_header, input_method_client_header,
   input_method_code],
  dependencies: [wayland_server, wayland_client, wlroots],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('input-panel', input_panel_test, timeout: 30)

touch_edges_test = executable(
  'test-touch-edges',
  ['tests/test_touch_edges.c', 'touch_edges.c', 'screen_edges.c', 'kconfig_file.c'],
  dependencies: [libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('touch-edges', touch_edges_test, timeout: 30)

touch_swipe_test = executable(
  'test-touch-swipe',
  ['tests/test_touch_swipe.c', 'touch_swipe.c'],
  dependencies: [libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('touch-swipe', touch_swipe_test, timeout: 30)

keyboard_avoid_test = executable(
  'test-keyboard-avoid',
  ['tests/test_keyboard_avoid.c', 'keyboard_avoid.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('keyboard-avoid', keyboard_avoid_test, timeout: 30)

input_panel_place_test = executable(
  'test-input-panel-place',
  ['tests/test_input_panel_place.c', 'input_panel_place.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('input-panel-place', input_panel_place_test, timeout: 30)

input_method_preedit_test = executable(
  'test-input-method-preedit',
  ['tests/test_input_method_preedit.c', 'input_method_preedit.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('input-method-preedit', input_method_preedit_test, timeout: 30)

if systemd.found()
  screensaver_host_test = executable(
    'test-screensaver-host',
    ['tests/test_screensaver_host.c', 'screensaver_host.c'],
    dependencies: [wayland_server, wlroots, systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('screensaver-host', screensaver_host_test, timeout: 60)
endif

if systemd.found()
  lock_logind_test = executable(
    'test-lock-logind',
    ['tests/test_lock_logind.c', 'lock_logind.c'],
    dependencies: [wayland_server, wlroots, systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('lock-logind', lock_logind_test, timeout: 60)
endif

launch_feedback_test = executable(
  'test-launch-feedback',
  ['tests/test_launch_feedback.c', 'launch_feedback.c'],
  dependencies: [libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('launch-feedback', launch_feedback_test, timeout: 30)

launch_icon_pipe_test = executable(
  'test-launch-icon-pipe',
  ['tests/test_launch_icon_pipe.c', 'launch_feedback.c'],
  dependencies: [libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('launch-icon-pipe', launch_icon_pipe_test, timeout: 30)
decoration_test = executable(
  'test-decoration',
  ['tests/test_decoration.c', 'decoration.c'],
  dependencies: [wayland_server, wlroots, libdrm, libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('decoration', decoration_test, timeout: 30)
activation_feedback_test = executable(
  'test-activation-feedback',
  ['tests/test_activation_feedback.c', 'activation_feedback.c', activation_feedback_header,
   activation_feedback_client_header, activation_feedback_code],
  dependencies: [wayland_server, wayland_client],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('activation-feedback', activation_feedback_test, timeout: 30)

session_restore_test = executable(
  'test-session-restore',
  ['tests/test_session_restore.c', 'session_restore.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('session-restore', session_restore_test, timeout: 60)

# Piece K (tracker #1017): Legacy X11 App Support settings and KWin's key filter.
xwayland_settings_test = executable(
  'test-xwayland-settings',
  ['tests/test_xwayland_settings.c', 'xwayland_settings.c', 'kconfig_file.c'],
  c_args: test_c_args,
  dependencies: [xkbcommon],
  include_directories: include_directories('.'),
)
test('xwayland-settings', xwayland_settings_test, timeout: 30)

# Piece K (tracker #1017): the pointer theme choice.
cursor_theme_test = executable(
  'test-cursor-theme',
  ['tests/test_cursor_theme.c', 'cursor_theme.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('cursor-theme', cursor_theme_test, timeout: 30)

tiling_test = executable(
  'test-tiling',
  ['tests/test_tiling.c', 'tiling.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('tiling', tiling_test, timeout: 30)

window_options_test = executable(
  'test-window-options',
  ['tests/test_window_options.c', 'window_options.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('window-options', window_options_test, timeout: 30)

# Desktop effects (piece F of tracker #1017): KDE's settings, curves, spring and geometry.
effects_test = executable(
  'test-effects',
  ['tests/test_effects.c', 'effects.c', 'kconfig_file.c'],
  dependencies: [libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('effects', effects_test, timeout: 30)

# Piece H (tracker #1017): who may take a screenshot and how the picture is laid out; KWin's /Effects, /Compositor
# and /Session objects.
screenshot_policy_test = executable(
  'test-screenshot-policy',
  ['tests/test_screenshot_policy.c', 'screenshot_policy.c'],
  dependencies: [libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('screenshot-policy', screenshot_policy_test, timeout: 30)
# Item 01 of tracker #1040: the interactive pick, and CaptureInteractive through the real service on a private bus.
screenshot_pick_test = executable(
  'test-screenshot-pick',
  ['tests/test_screenshot_pick.c', 'screenshot_pick.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('screenshot-pick', screenshot_pick_test, timeout: 30)
# The shell's private connection after a restart (tracker #1031, #1040).
private_reconnect_test = executable(
  'test-private-reconnect',
  ['tests/test_private_reconnect.c', 'private_reconnect.c', 'session_process.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('private-reconnect', private_reconnect_test, args: [private_connect.full_path()], depends: private_connect,
  timeout: 30)
if systemd.found()
  kwin_screenshot_interactive_test = executable(
    'test-kwin-screenshot-interactive',
    ['tests/test_kwin_screenshot_interactive.c', 'kwin_screenshot.c', 'caller_identity.c', 'screenshot_policy.c',
     capture_header, capture_code, capture_copy_header, foreign_toplevel_code],
    dependencies: [wayland_server, wlroots, systemd, pixman, libm],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kwin-screenshot-interactive', kwin_screenshot_interactive_test, timeout: 60)
endif
if systemd.found()
  kwin_dbus_objects_test = executable(
    'test-kwin-dbus-objects',
    ['tests/test_kwin_dbus_objects.c', 'kwin_effects_dbus.c', 'kwin_compositor_dbus.c', 'kwin_session_dbus.c'],
    dependencies: [wlroots, systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kwin-dbus-objects', kwin_dbus_objects_test, timeout: 60)
  kwin_virtual_keyboard_test = executable(
    'test-kwin-virtual-keyboard-dbus',
    ['tests/test_kwin_virtual_keyboard_dbus.c', 'kwin_virtual_keyboard_dbus.c'],
    dependencies: [systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kwin-virtual-keyboard-dbus', kwin_virtual_keyboard_test, timeout: 60)
endif

screen_edges_test = executable(
  'test-screen-edges',
  ['tests/test_screen_edges.c', 'screen_edges.c', 'kconfig_file.c'],
  dependencies: [libm],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('screen-edges', screen_edges_test, timeout: 30)
a11y_effects_test = executable(
  'test-a11y-effects',
  ['tests/test_a11y_effects.c', 'a11y_effects.c', 'kconfig_file.c'],
  dependencies: [libm, xkbcommon],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('a11y-effects', a11y_effects_test, timeout: 30)

window_rules_test = executable(
  'test-window-rules',
  ['tests/test_window_rules.c', 'window_rules.c', 'kconfig_file.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('window-rules', window_rules_test, timeout: 30)

window_desktops_test = executable(
  'test-window-desktops',
  ['tests/test_window_desktops.c', 'window_desktops.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('window-desktops', window_desktops_test, timeout: 30)

custom_tiles_test = executable(
  'test-custom-tiles',
  ['tests/test_custom_tiles.c', 'custom_tiles.c', 'json_reader.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
  dependencies: [libm],
)
test('custom-tiles', custom_tiles_test, timeout: 30)

tile_editor_test = executable(
  'test-tile-editor',
  ['tests/test_tile_editor.c', 'tile_editor.c', 'custom_tiles.c', 'json_reader.c'],
  c_args: test_c_args,
  include_directories: include_directories('.'),
  dependencies: [wayland_server, wlroots, libdrm, pangocairo, libm],
)
test('tile-editor', tile_editor_test, timeout: 30)

window_menu_test = executable(
  'test-window-menu',
  ['tests/test_window_menu.c', 'window_menu.c'],
  dependencies: [wayland_server, wlroots, libdrm, pangocairo],
  c_args: test_c_args,
  include_directories: include_directories('.'),
)
test('window-menu', window_menu_test, timeout: 30)

if systemd.found()
  kwin_window_info_test = executable(
    'test-kwin-window-info',
    ['tests/test_kwin_window_info.c', 'kwin_window_info.c'],
    dependencies: [systemd],
    c_args: test_c_args + ['-DMYTOP_HAVE_LOGIND'],
    include_directories: include_directories('.'),
  )
  test('kwin-window-info', kwin_window_info_test, timeout: 60)
endif

# Native Wayland wire test of the virtual host's connection-level authority.
# Full rendering/input qualification remains a separate headless integration.
headless_host_test = executable(
  'test-headless-host',
  ['tests/test_headless_host.c', 'headless_host.c'],
  include_directories: include_directories('.'),
  dependencies: [wayland_server, wayland_client],
)
test('headless-host', headless_host_test, timeout: 30)

# Separate real syscall fixture: this is mandatory in normal native CI.
test('headless-host-unconnected', headless_host_test, args: ['--unconnected-socket'], timeout: 30)

# Android and other local hosts may transfer the private compositor endpoint
# through a credentialed one-shot Unix broker before exec.
executable('mytop-host-attach', 'headless_host_attach.c', install: true)
