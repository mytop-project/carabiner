# Troubleshoot the preview session selector

Use the sign-in screen to switch sessions on a system already prepared for the Fedora 45 preview. Save open work and sign out before switching. The preview and stock sessions have separate entries. [Session names and launcher sources](lavender-lilac.md#choose-a-session)

| What you see | What to do |
| --- | --- |
| Both entries are available | Note the stock entry before selecting **Lavender (Preview)** or **Lilac (Preview)**. To switch back, sign out and select **Plasma (Wayland)** or **Plasma Mobile** for the same desktop or mobile environment. |
| Only the stock entry appears | Sign in to stock. Record the exact entries the selector shows and ask the preview owner to confirm the installed candidate and its session entries. |
| The preview returns to the sign-in screen | Record the selected entry, the last visible step and any message. If the stock entry is available, select it and record whether sign-in succeeds. |
| The sign-in screen or stock entry is unavailable | Stop the trial and hand the system state to the desktop owner. In a review VM, report whether console access or a recovery snapshot is available. Keep package and greeter changes with the desktop owner. |

## What to include in a support report

Record the Fedora image, candidate package versions, selected entry, and whether the issue happened before the selector appeared, during sign-in, or after the shell loaded. Include the outcome of any stock sign-in attempt and attach a short relevant excerpt with personal details removed. Maintainers can use the [acceptance worksheet](fedora45-preview-acceptance.md) to tie the report to the artifact manifests and record the actual compositor.

The wiring RPM runs passed for Workspace `8e959ca1a6f7b05462c6985505b6198271b92fd0` and Carabiner `b1431b1eb7e3608ed4054ee1a0c70283fb6b6c8f`. The corresponding graphical sign-in, sign-out, and stock fallback still need evidence from a VM with the matching artifacts installed. [Workspace wiring RPM run](https://github.com/mytop-project/lavender-workspace/actions/runs/47166277713) · [Carabiner wiring RPM run](https://github.com/mytop-project/carabiner/actions/runs/47166270395)
