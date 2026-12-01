project('mytop-compositor', 'c', default_options: ['c_std=c11', 'warning_level=2'])

wayland_server = dependency('wayland-server')
wayland_protocols = dependency('wayland-protocols')
wlroots = dependency('wlroots-0.19', version: ['>=0.19.0', '<0.20.0'])
xkbcommon = dependency('xkbcommon')
scanner = find_program('wayland-scanner')

xdg_shell_header = custom_target(
  'xdg-shell-header',
  input: wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'stable/xdg-shell/xdg-shell.xml',
  output: 'xdg-shell-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

executable(
  'mytop-compositor',
  ['main.c', xdg_shell_header],
  dependencies: [wayland_server, wlroots, xkbcommon],
  c_args: ['-DWLR_USE_UNSTABLE', '-D_POSIX_C_SOURCE=200809L'],
  install: true,
)
