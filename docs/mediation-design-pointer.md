# Mediation design: the parts that govern Carabiner

The full design is `rainbow-virt-daemon/docs/design/qubes-class-mediation-design.md` (design only, not implemented).
Carabiner owns, in that document:

- Section 1: workload-aware windows and unforgeable labels (per-compartment socket, client classes, label drawing, focus
  rules). Decision D1 (per-compartment socket or `wp_security_context_v1`), D8 (focus-steal window).
- Section 2: mediated clipboard and drag-and-drop (two-step transfer, limits, D2 chords, D3 numbers, D9 drag-and-drop).
- Section 5.4: indicators for capture, microphone and camera.

The daemon decides allow, ask or deny and keeps the audit log; Carabiner enforces what it sees (connections, gestures,
surfaces). Rule: enforcement and evidence travel together (section 0).
