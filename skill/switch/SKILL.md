---
name: switch
description: Access a CFW Nintendo Switch via nxw (Wi-Fi sys-autopilot + native USB MTP).
---

# Switch (`nxw`)

`nxw [-w|-m] [-s STORAGE] <cmd>` — auto Wi-Fi (`sys-autopilot`, no auth) → USB MTP (`libmtp`).
JSON on stdout (raw bytes for `cat`/`tail`), errors on stderr.

- `status` → `{"wifi": ...|null, "mtp": ...|null}`
- `ls [path]` → `[{"name", "type": "file"|"dir", "size"}]`
- `cat <path>` / `tail <path> [bytes]` → raw bytes
- `get <path> [local]` / `put <path> <local>` / `rm <path>` / `mkdir <path>` → `{"ok": true, ...}`
- Wi-Fi only: `hash <path>`, `shot [local]`, `kill`, `reboot`, `tap|hold|release <BTN..>`, `stick <x> <y> <ms> [side]`, `attach|detach`
