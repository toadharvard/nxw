import hashlib
import http.server
import json
import os
import stat
import subprocess
import tempfile
import threading
import unittest
import urllib.parse

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NXW_BIN = os.path.join(REPO_ROOT, "bin", "nxw")


class MockAutopilotHandler(http.server.BaseHTTPRequestHandler):
    files = {}
    last_post = None

    def log_message(self, fmt, *args):
        pass

    def _send_json(self, obj, code=200):
        raw = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(parsed.query)
        if parsed.path == "/status":
            self._send_json({"ok": True, "version": "test"})
        elif parsed.path == "/files":
            p = qs.get("path", ["/"])[0]
            if p == "/switch":
                self._send_json({
                    "entries": [
                        {"name": "app.nro", "type": "file", "size": 123},
                        {"name": "logs", "type": "directory"},
                    ]
                })
            elif p in self.files:
                data = self.files[p]
                if "offset" in qs:
                    off = int(qs["offset"][0])
                    data = data[off:]
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
            else:
                self.send_error(404)
        elif parsed.path == "/files/hash":
            p = qs.get("path", [""])[0]
            if p in self.files:
                h = hashlib.sha256(self.files[p]).hexdigest()
                self._send_json({"hash": h})
            else:
                self.send_error(404)
        elif parsed.path == "/screenshot":
            img = b"\xff\xd8\xff\xe0MOCKJPG"
            self.send_response(200)
            self.send_header("Content-Length", str(len(img)))
            self.end_headers()
            self.wfile.write(img)
        else:
            self.send_error(404)

    def do_PUT(self):
        parsed = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(parsed.query)
        if parsed.path == "/files":
            p = qs["path"][0]
            length = int(self.headers.get("Content-Length", "0"))
            self.files[p] = self.rfile.read(length)
            self._send_json({"ok": True})
        else:
            self.send_error(404)

    def do_DELETE(self):
        parsed = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(parsed.query)
        if parsed.path == "/files":
            p = qs["path"][0]
            self.files.pop(p, None)
            self._send_json({"ok": True})
        else:
            self.send_error(404)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length) if length else b""
        MockAutopilotHandler.last_post = (self.path, body.decode("utf-8", "replace"))
        self._send_json({"ok": True, "path": self.path})


MOCK_MTP_SCRIPT = """#!/usr/bin/env python3
import json, os, sys
args = sys.argv[1:]
storage = None
if len(args) >= 2 and args[0] == "-s":
    storage = args[1]
    args = args[2:]
cmd, rest = args[0], args[1:]
if cmd == "status":
    print(json.dumps({"model": "MockSwitch", "friendly": "DBI", "storages": [{"id": "0x1", "name": "External SD Card", "free_bytes": 1000, "max_bytes": 2000}]}))
elif cmd == "ls":
    print(json.dumps([{"name": "from_mtp.nro", "type": "file", "size": 42}]))
elif cmd == "cat":
    sys.stdout.buffer.write(b"0123456789abcdef")
elif cmd == "get":
    out = rest[1] if len(rest) > 1 else os.path.basename(rest[0])
    with open(out, "wb") as f:
        f.write(b"mtpdata")
    print(json.dumps({"ok": True, "transport": "mtp", "remote": rest[0], "local": out, "size": 7}))
elif cmd == "put":
    sz = os.path.getsize(rest[1])
    print(json.dumps({"ok": True, "transport": "mtp", "remote": rest[0], "local": rest[1], "size": sz, "storage": storage}))
elif cmd == "rm":
    print(json.dumps({"ok": True, "transport": "mtp", "remote": rest[0]}))
elif cmd == "mkdir":
    print(json.dumps({"ok": True, "transport": "mtp", "remote": rest[0]}))
else:
    sys.exit(64)
"""


class TestNXW(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        MockAutopilotHandler.files = {"/log.txt": b"hello world 1234567890"}
        cls.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), MockAutopilotHandler)
        cls.port = cls.server.server_address[1]
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()

        cls.tmpdir = tempfile.TemporaryDirectory()
        cls.mock_mtp = os.path.join(cls.tmpdir.name, "mock-mtp")
        with open(cls.mock_mtp, "w", encoding="utf-8") as f:
            f.write(MOCK_MTP_SCRIPT)
        os.chmod(cls.mock_mtp, stat.S_IRWXU)

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.tmpdir.cleanup()

    def run_nxw(self, *args, host=None, mtp_bin=None):
        env = os.environ.copy()
        env["NXW_HOST"] = host if host is not None else f"127.0.0.1:{self.port}"
        env["NXW_MTP_BIN"] = mtp_bin if mtp_bin is not None else self.mock_mtp
        env.pop("NXW_TRANSPORT", None)
        env.pop("NXW_STORAGE", None)
        return subprocess.run([NXW_BIN, *args], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    def test_status_both(self):
        p = self.run_nxw("status")
        self.assertEqual(p.returncode, 0, p.stderr)
        data = json.loads(p.stdout)
        self.assertEqual(data["wifi"]["version"], "test")
        self.assertEqual(data["mtp"]["model"], "MockSwitch")

    def test_wifi_ls_cat_tail_put_get_hash_rm(self):
        p = self.run_nxw("ls", "/switch")
        self.assertEqual(p.returncode, 0, p.stderr)
        entries = json.loads(p.stdout)
        self.assertEqual(entries, [
            {"name": "app.nro", "type": "file", "size": 123},
            {"name": "logs", "type": "dir", "size": 0},
        ])

        p = self.run_nxw("cat", "/log.txt")
        self.assertEqual(p.returncode, 0)
        self.assertEqual(p.stdout, b"hello world 1234567890")

        p = self.run_nxw("tail", "/log.txt", "4")
        self.assertEqual(p.returncode, 0)
        self.assertEqual(p.stdout, b"7890")

        src = os.path.join(self.tmpdir.name, "up.bin")
        with open(src, "wb") as f:
            f.write(b"payload-bytes")
        p = self.run_nxw("put", "/new.bin", src)
        self.assertEqual(p.returncode, 0, p.stderr)
        res = json.loads(p.stdout)
        self.assertTrue(res["ok"])
        self.assertEqual(res["transport"], "wifi")
        self.assertEqual(res["sha256"], hashlib.sha256(b"payload-bytes").hexdigest())

        dst = os.path.join(self.tmpdir.name, "down.bin")
        p = self.run_nxw("get", "/new.bin", dst)
        self.assertEqual(p.returncode, 0, p.stderr)
        with open(dst, "rb") as f:
            self.assertEqual(f.read(), b"payload-bytes")

        p = self.run_nxw("hash", "/new.bin")
        self.assertEqual(json.loads(p.stdout)["sha256"], res["sha256"])

        p = self.run_nxw("rm", "/new.bin")
        self.assertEqual(json.loads(p.stdout), {"ok": True, "transport": "wifi", "remote": "/new.bin"})

    def test_wifi_shot_and_control(self):
        shot = os.path.join(self.tmpdir.name, "s.jpg")
        p = self.run_nxw("shot", shot)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(json.loads(p.stdout)["local"], shot)

        p = self.run_nxw("tap", "A", "B")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(MockAutopilotHandler.last_post[0], "/input/tap")
        self.assertEqual(json.loads(MockAutopilotHandler.last_post[1])["buttons"], ["A", "B"])

    def test_auto_fallback_to_mtp_and_forced_mtp(self):
        # Unreachable Wi-Fi host -> auto fallback to MTP
        p = self.run_nxw("ls", "/", host="127.0.0.1:1")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(json.loads(p.stdout), [{"name": "from_mtp.nro", "type": "file", "size": 42}])

        p = self.run_nxw("-m", "tail", "/f", "4")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(p.stdout, b"cdef")

        src = os.path.join(self.tmpdir.name, "game.nsp")
        with open(src, "wb") as f:
            f.write(b"12345")
        p = self.run_nxw("-m", "-s", "SD Card install", "put", "/game.nsp", src)
        self.assertEqual(p.returncode, 0, p.stderr)
        res = json.loads(p.stdout)
        self.assertEqual(res["transport"], "mtp")
        self.assertEqual(res["storage"], "SD Card install")


if __name__ == "__main__":
    unittest.main()
