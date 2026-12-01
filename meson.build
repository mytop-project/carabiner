project('mytop-compositor', 'c', default_options: ['c_std=c11', 'warning_level=2'])

wayland_server = dependency('wayland-server')
wayland_protocols = dependency('wayland-protocols')
wlroots = dependency('wlroots-0.19', version: ['>=0.19.0', '<0.20.0'])
xkbcommon = dependency('xkbcommon')
scanner = find_program('wayland-scanner')
cc = meson.get_compiler('c')

xdg_shell_header = custom_target(
  'xdg-shell-header',
  input: wayland_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'stable/xdg-shell/xdg-shell.xml',
  output: 'xdg-shell-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

protocol_headers = [xdg_shell_header]
if not cc.has_header('wlr-layer-shell-unstable-v1-protocol.h', dependencies: [wlroots, wayland_server])
  wlroots_source_dir = get_option('wlroots_source_dir')
  if wlroots_source_dir == ''
    error('Set -Dwlroots_source_dir to the matching wlroots checkout to generate the layer-shell header')
  endif
  protocol_headers += [custom_target(
    'layer-shell-header',
    input: wlroots_source_dir / 'protocol/wlr-layer-shell-unstable-v1.xml',
    output: 'wlr-layer-shell-unstable-v1-protocol.h',
    command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  )]
endif

executable(
  'mytop-compositor',
  ['main.c', 'session_process.c'] + protocol_headers,
  dependencies: [wayland_server, wlroots, xkbcommon],
  c_args: ['-DWLR_USE_UNSTABLE', '-D_POSIX_C_SOURCE=200809L'],
  install: true,
)
