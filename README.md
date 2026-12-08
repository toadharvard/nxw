# nxw

Minimal, scriptable CLI for a CFW Nintendo Switch over **Wi-Fi** (`sys-autopilot`, no auth) and **native USB MTP** (`libmtp`, uncached).

No background daemon, no MCP server, no journals, no artificial path restrictions. Every command emits JSON on stdout (except `cat`/`tail`, which stream raw bytes) and errors on stderr.

## Install

Requires `libmtp` (`brew install libmtp` on macOS, `apt install libmtp-dev pkg-config` on Debian/Ubuntu) and Python 3.

```sh
git clone https://github.com/toadharvard/nxw.git
cd nxw
make install
```

Set your Switch Wi-Fi address once:

```sh
mkdir -p ~/.config/nxw
echo "192.168.0.18:4150" > ~/.config/nxw/host
```

(Or pass `NXW_HOST=host:port` per invocation.)

Optional: install the short agent skill into `~/.agents/skills`, `~/.claude/skills`, `~/.codex/skills`:

```sh
make install-skill
```

## Usage

```sh
nxw [-w|--wifi | -m|--mtp] [-s STORAGE] <command> [args...]
```

File commands default to **auto** mode: try Wi-Fi first, fall back to USB MTP if Wi-Fi is unreachable. Pass `-m` for direct USB MTP (recommended for large NRO uploads when DBI MTP Responder is open) or `-w` for Wi-Fi only.

| Command | Output | Transport |
| --- | --- | --- |
| `nxw status` | `{"wifi": {...}\|null, "mtp": {"model", "friendly", "storages": [...]} \| null}` | Wi-Fi + MTP |
| `nxw ls [path]` | `[{"name", "type": "file"\|"dir", "size"}]` | auto |
| `nxw cat <path>` | raw bytes | auto |
| `nxw tail <path> [bytes]` | raw bytes (default 8192) | auto |
| `nxw get <path> [local]` | `{"ok": true, "transport", "remote", "local", "size"}` | auto |
| `nxw put <path> <local>` | `{"ok": true, "transport", "remote", "local", "size", "sha256"?}` | auto |
| `nxw rm <path>` | `{"ok": true, "transport", "remote"}` | auto |
| `nxw mkdir <path>` | `{"ok": true, "transport": "mtp", "remote"}` | MTP |
| `nxw hash <path>` | `{"remote", "sha256"}` | Wi-Fi |
| `nxw shot [local]` | `{"ok": true, "local", "size"}` | Wi-Fi |
| `nxw kill` / `nxw reboot` | server JSON | Wi-Fi |
| `nxw tap\|hold\|release <BTN..>` | server JSON (`NXW_MS=350`) | Wi-Fi |
| `nxw stick <x> <y> <ms> [side]` | server JSON | Wi-Fi |
| `nxw attach\|detach` | server JSON | Wi-Fi |

### DBI virtual storages

MTP selects `External SD Card` by default. Target another DBI storage with `-s`:

```sh
nxw -m -s "SD Card install" put /game.nsp ./game.nsp
```

### Chaining in Python

```python
import json, subprocess

def nxw(*args):
    return json.loads(subprocess.check_output(["nxw", *args]))

st = nxw("status")
files = nxw("ls", "/switch")
nxw("put", "/switch/app/app.nro", "./build/app.nro")
log = subprocess.check_output(["nxw", "tail", "/switch/app/log.txt", "4096"]).decode()
```

## Test

```sh
make test
```
