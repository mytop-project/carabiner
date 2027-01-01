# Input method v1 bridge (design note)

Status: design plus the first slice (the lifecycle module, not yet wired into
`main.c`). Nothing here types a character yet.

## Why

The Plasma on-screen keyboard (`plasma-keyboard`) is an input method client of
`zwp_input_method_v1` and `zwp_input_panel_v1` (the legacy Weston protocols,
`input-method-unstable-v1`). It is a separate process. Carabiner today serves
`zwp_text_input_v3` to applications (wlroots `wlr_text_input_manager_v3`) and
has its own `mytop_virtual_keyboard_v1` state for the shell, but nothing for an
input method to attach to, so the keyboard can neither learn that a text field
is focused nor send text back.

## Objects

| Object | Direction | Role |
|---|---|---|
| `zwp_text_input_v3` | application to compositor | Already served. The application enables it, sends surrounding text, content type and cursor rectangle, and receives `commit_string`, `preedit_string`, `delete_surrounding_text`, `done`. |
| `zwp_input_method_v1` (global) | compositor to input method | One bound client. The compositor sends `activate(context)` when a text input gains focus and is enabled, `deactivate(context)` when it stops. |
| `zwp_input_method_context_v1` | both | One per activation. The compositor sends `surrounding_text`, `content_type`, `reset`, `commit_state(serial)`. The input method sends `commit_string`, `preedit_string`, `preedit_styling`, `preedit_cursor`, `delete_surrounding_text`, `cursor_position`, `keysym`, `language`, `text_direction`. |
| `zwp_input_panel_v1` and `_surface_v1` | input method to compositor | The keyboard's own window. `set_toplevel(output, position)` or `set_overlay_panel`. |

## Who owns what

The text-input state stays where it is: `struct text_input` in `main.c`, fed
by wlroots, with `update_text_input_support` deriving the virtual keyboard
state. The bridge is a translator with no state of its own beyond the active
context and the serial:

1. Text input enabled and focused: create a context, send `activate`, then
   the current `content_type`, `surrounding_text` and `commit_state(serial)`.
2. Text input commits new state (cursor, surrounding text, content type): send
   the same to the context, with the next serial.
3. Context requests are applied to the text input of the focused client:
   `commit_string` and `preedit_string` become `wlr_text_input_v3_send_*`
   followed by `send_done`; `delete_surrounding_text` the same;
   `keysym` becomes a key event delivered to that client's keyboard.
   A request carrying a serial older than the last committed state is dropped,
   as the protocol asks.
4. Focus leaves or the text input disables: send `deactivate`, destroy the
   context, discard any preedit.

How it differs from today's serving: today the compositor only answers the
application and reports a boolean to the shell. The bridge adds a second
client with write access to what the focused application receives as typed
text. That is the sensitive part.

## Trust

An input method can type into any focused application and sees its surrounding
text. Only one designated client may bind `zwp_input_method_v1`. The shell
connection (`panel_client`) is plasmashell, but `plasma-keyboard` is its own
process, so a rule "visible to `panel_client`" would not reach it. Decision
needed before wiring: which launch path gives the keyboard a connection the
compositor can recognise (a socket passed by the session, as with the
shortcuts helper) and whether it also gets `zwp_input_panel_v1`. Until then the
global is not created, and the module serves no one.

Not enforceable by the compositor: that the keyboard process is the real
`plasma-keyboard`. The gate identifies a connection, not a program.

## Slices

1. **Done here:** `input_method_v1.c`, the global and context lifecycle with
   host callbacks for the context requests, and a headless test. Not created
   in `main.c`.
2. Wire it: the trust decision above, creation in a private session, the
   steps 1 to 4 translation against `struct text_input`, `keysym` delivery.
3. `zwp_input_panel_v1`: place the keyboard window (overlay panel above
   windows, anchored to the bottom of the focused output, work-area aware).
4. Run `plasma-keyboard` in the testbed and type into a text field.

## fcitx5 and ibus (tracker #1017, piece G)

KWin 6.8.4 has no input-method v2: fcitx5 and ibus are KWin's input method
over v1, started from their own desktop files like the on-screen keyboard.
What that adds here:

- `grab_keyboard`: a `wl_keyboard` owned by the active context. It gets the
  keymap, repeat info (v4+ only) and modifiers when created, the keymap again
  after a layout change, and every key that would otherwise go to the focused
  window (after lock screen, compositor and global shortcuts). The input
  method's `key` and `modifiers` go to the focused window. KWin:
  `InputMethod::installKeyboardGrab`, `InputEventFilter::passToInputMethod`.
- `preedit_cursor` and `preedit_styling` set the text-input-v3 preedit
  cursor as KWin's `setPreeditString` does (`input_method_preedit.c`).
- The `commit` text of `preedit_string` is committed when a key goes to the
  window without a grab or a click or touch lands in it, then the context is
  reset (KWin's `commitPendingText`).
- The Exec line may use Desktop Entry quoting (ibus's does).
- The input method gets XWayland's `DISPLAY`, for XIM.

## Not covered

`modifiers_map`, `cursor_position`, text direction and language hints
(accepted and ignored, as KWin does for text-input-v3), the input-method v2
protocol that wlroots offers (KWin has none), and the
`org_kde_plasma_window_management` interface fcitx5's desktop file asks for
(not granted: it controls every window).
