# Carabiner ↔ rainbow-decoration protocol (version 1)

Server-side window decorations drawn with KDE's decoration plug-ins (tracker #1017, K21). The structs are in
`decoration_protocol.h`; this page is the contract both sides follow. Change both sides and bump
`RDP_VERSION` together.

## Transport
- Carabiner starts `rainbow-decoration --fd 3` with one end of a `SOCK_SEQPACKET` socketpair on fd 3.
- One message per packet. Every message starts with `struct rdp_header {type, window}`. Fixed-size messages
  must have exactly their struct's size; text messages are the header plus 0–512 bytes of UTF-8.
- Pixels travel as a memfd attached with `SCM_RIGHTS` to `RDP_FRAME` and `RDP_SHADOW`. The memfd must carry
  `F_SEAL_SHRINK` and be at least `stride * height` bytes, or carabiner ignores it. Format: ARGB8888,
  premultiplied (`QImage::Format_ARGB32_Premultiplied` on little-endian).
- Window ids are carabiner's, never 0.

## Carabiner → helper
| Message | When | Payload |
|---|---|---|
| `RDP_WINDOW_NEW` | a window wants a server-side decoration and the helper said `ready` | header only |
| `RDP_WINDOW_STATE` | after NEW, and whenever size, scale or state changes | `rdp_window_state` |
| `RDP_WINDOW_TITLE`, `RDP_WINDOW_APP_ID` | after NEW and on change | UTF-8 text |
| `RDP_WINDOW_DESTROY` | the window is gone or draws its own decoration again | header only |
| `RDP_POINTER` | pointer on the frame: motion (the first after a leave is the enter), leave, press, release, axis | `rdp_pointer`, frame coordinates |
| `RDP_FRAME_DONE` | carabiner copied the frame with this serial; the helper may draw the next | `rdp_frame_done` |

Nothing is sent before the first `RDP_HELLO`. After `RDP_HELLO` with `ready = 0` carabiner withdraws every
window (no DESTROY needed); after a later `ready = 1` it announces them again.

## Helper → carabiner
| Message | When | Payload |
|---|---|---|
| `RDP_HELLO` | once the plug-in is loaded or failed; again when `ready` or the input settings change | version, ready, double-click interval, drag distance, titlebar double-click command |
| `RDP_BORDERS` | the decoration's borders, resize-only borders or titlebar changed (logical pixels, whole) | `rdp_borders` |
| `RDP_FRAME` | after drawing; one in flight per window until `RDP_FRAME_DONE` | `rdp_frame` + memfd |
| `RDP_SHADOW` | the decoration's shadow changed (`present = 0`: none, no fd) | `rdp_shadow` + memfd |
| `RDP_SECTION` | the frame section under the pointer changed (Qt::WindowFrameSection) | `rdp_section_message` |
| `RDP_PRESS_RESULT` | after every `RDP_POINTER` press: whether the decoration took it, and the section | `rdp_press_result` |
| `RDP_REQUEST` | a button or the decoration asked for close, minimise, maximise, the window menu… | `rdp_request` |
| `RDP_TOOLTIP` | a button's tooltip, after KWin's wake-up delay (700 ms, or 20 ms right after another); `present = 0` hides it | `rdp_tooltip` + memfd (`present = 1`) |

Messages for a window carabiner already destroyed are dropped; that is normal, they crossed its DESTROY.

## Frame layout
The frame is the client area plus `left/top/right/bottom` borders, logical pixels, origin at the frame's top-left
corner. `RDP_FRAME` packs four strips into one atlas drawn at `scale / 120`: top (full width, titlebar), bottom
(full width), left and right (client height). Each `*_rect` is the strip's pixel rectangle in the atlas; an empty
strip has width or height 0. Carabiner shows them at the current frame size, stretching an older frame until the
next arrives.

The shadow is KDecoration3::DecorationShadow: an image whose `inner` rect is the centre slice; carabiner draws the
eight outer slices around the frame, reaching `padding_*` past it. Shadows take no input.

## Input rules (carabiner side, as KWin)
A press the decoration didn't take (`accepted = 0`) starts KWin's delayed move or resize once the pointer moves
the drag distance (Manhattan length) from the press: titlebar moves, edges and corners resize. Two such left
presses on the same section within the double-click interval run the titlebar double-click command. A right press
on the titlebar asks for the window menu.

## Tooltips (carabiner side)
- Shown only while the pointer is on that window's frame with no button held; a tooltip that arrives after the
  pointer left or pressed is dropped. Leaving the frame, a press, the frame being hidden or the window going
  away takes it down without waiting for the helper.
- Placed as Qt 6's `QTipLabel::placeTip`: 2 px right of the pointer and one cursor height below it (beside the
  pointer when the cursor is more than twice the tooltip's height), moved left or above when it would leave the
  display, then kept on the display. It takes no input and sits in the overlay layer.
- The image is `image_width x image_height` pixels drawn at `scale`; it is shown at that size divided by the
  scale. Sides over `RDP_MAX_TOOLTIP_SIDE` and fds that can shrink are refused.


## Touch and pens (carabiner side)
- Touch follows KWin's `DecorationEventFilter::touchDown/touchMotion/touchUp`: the first finger on a frame is a
  hover move to it and a left press; its motion is pointer motion (a drag past the drag distance moves or resizes);
  lifting is a left release and a leave. Fingers that land while it is down are swallowed. A cancelled finger is
  released away from every button, so it clicks nothing. The helper sees ordinary `RDP_POINTER` messages.
- Pens follow `tabletToolEvent`: proximity and motion are pointer motion, the tip is the left button, leaving
  proximity is a leave.
