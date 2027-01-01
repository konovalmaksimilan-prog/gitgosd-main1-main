#!/usr/bin/env python3
"""Account gate for the larphop loader.

The loader never talks to Tilda. Tilda only notifies this process that a
named account should be extended. The DLL stays in data/module.dll on this
machine and is sent only after a live session.

Python 3.9+ standard library. No packages to install.
"""

from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import secrets
import sqlite3
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

NAME_OK = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
ALLOWED_DAYS = (7, 30, 90, 365)
PRODUCT_DAYS = {"menu": 7, "bhop": 30, "changer": 30, "full": 30}
MAX_JSON = 8192
MAX_FORM = 16384
MAX_MODULE = 20 * 1024 * 1024
FAIL_LIMIT = 8
FAIL_WINDOW = 600


def now() -> int:
    return int(time.time())


def token_hash(token: str) -> str:
    return hashlib.sha256(token.encode("utf-8")).hexdigest()


def password_hash(password: str, salt: bytes, rounds: int) -> bytes:
    return hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, rounds, dklen=32)


class Gate:
    def __init__(self, data: Path, rounds: int = 200_000) -> None:
        self.data = data
        self.rounds = rounds
        self.data.mkdir(parents=True, exist_ok=True)
        self.module_path = data / "module.dll"
        self.secret_path = data / "webhook.secret"
        self.lock = threading.Lock()
        self.fails: dict[str, tuple[int, int]] = {}
        self.conn = sqlite3.connect(data / "gate.db", check_same_thread=False)
        self.conn.row_factory = sqlite3.Row
        self.conn.execute("PRAGMA journal_mode=WAL")
        self.conn.execute(
            """
            CREATE TABLE IF NOT EXISTS users (
                name TEXT PRIMARY KEY,
                salt BLOB NOT NULL,
                hash BLOB NOT NULL,
                rounds INTEGER NOT NULL,
                until INTEGER NOT NULL,
                token_hash TEXT,
                hwid TEXT
            )
            """
        )
        self.conn.commit()
        columns = {row[1] for row in self.conn.execute("PRAGMA table_info(users)")}
        if "product" not in columns:
            self.conn.execute("ALTER TABLE users ADD COLUMN product TEXT NOT NULL DEFAULT ''")
            self.conn.commit()

    def close(self) -> None:
        self.conn.close()

    def secret(self) -> str:
        if not self.secret_path.exists():
            self.secret_path.write_text(secrets.token_urlsafe(24) + "\n", encoding="utf-8")
        return self.secret_path.read_text(encoding="utf-8").strip()

    def limited(self, ip: str) -> bool:
        with self.lock:
            start, count = self.fails.get(ip, (now(), 0))
            if now() - start > FAIL_WINDOW:
                return False
            return count >= FAIL_LIMIT

    def mark_fail(self, ip: str) -> None:
        with self.lock:
            start, count = self.fails.get(ip, (now(), 0))
            if now() - start > FAIL_WINDOW:
                start, count = now(), 0
            self.fails[ip] = (start, count + 1)

    def clear_fail(self, ip: str) -> None:
        with self.lock:
            self.fails.pop(ip, None)

    def _name_ok(self, name: str) -> bool:
        return 3 <= len(name) <= 32 and all(ch in NAME_OK for ch in name)

    def register(self, name: str, password: str) -> tuple[int, dict]:
        if not self._name_ok(name):
            return 400, {"ok": False, "error": "bad_name"}
        if not isinstance(password, str) or not 6 <= len(password) <= 128:
            return 400, {"ok": False, "error": "short_password"}
        salt = secrets.token_bytes(16)
        digest = password_hash(password, salt, self.rounds)
        with self.lock:
            row = self.conn.execute("SELECT name FROM users WHERE name = ?", (name,)).fetchone()
            if row:
                return 409, {"ok": False, "error": "exists"}
            self.conn.execute(
                "INSERT INTO users (name, salt, hash, rounds, until, token_hash, hwid) VALUES (?, ?, ?, ?, 0, NULL, NULL)",
                (name, salt, digest, self.rounds),
            )
            self.conn.commit()
        return 200, {"ok": True, "created": True}

    def _user(self, name: str) -> sqlite3.Row | None:
        return self.conn.execute("SELECT * FROM users WHERE name = ?", (name,)).fetchone()

    def login(self, name: str, password: str, hwid: str, ip: str) -> tuple[int, dict]:
        if self.limited(ip):
            return 429, {"ok": False, "error": "rate"}
        if not self._name_ok(name) or not isinstance(password, str):
            self.mark_fail(ip)
            return 401, {"ok": False, "error": "bad_password"}
        with self.lock:
            row = self._user(name)
            if row is None:
                missing = True
                digest_ok = False
                until = 0
            else:
                missing = False
                digest = password_hash(password, bytes(row["salt"]), int(row["rounds"]))
                digest_ok = hmac.compare_digest(digest, bytes(row["hash"]))
                until = int(row["until"])
            product = (row["product"] or "") if row is not None else ""
            token = None
            if not missing and digest_ok and until > now():
                token = secrets.token_urlsafe(32)
                self.conn.execute(
                    "UPDATE users SET token_hash = ?, hwid = ? WHERE name = ?",
                    (token_hash(token), (hwid or "")[:80], name),
                )
                self.conn.commit()
        if token:
            self.clear_fail(ip)
            return 200, {"ok": True, "token": token, "name": name, "until": until, "product": product}
        if not missing and digest_ok:
            return 402, {"ok": False, "error": "unpaid"}
        self.mark_fail(ip)
        return 401, {"ok": False, "error": "bad_password"}

    def _by_token(self, header: str | None) -> sqlite3.Row | None:
        if not header or not header.startswith("Bearer "):
            return None
        token = header[7:].strip()
        if not token:
            return None
        digest = token_hash(token)
        with self.lock:
            return self.conn.execute("SELECT * FROM users WHERE token_hash = ?", (digest,)).fetchone()

    def heartbeat(self, header: str | None) -> tuple[int, dict]:
        row = self._by_token(header)
        if row is None:
            return 401, {"ok": False, "error": "unauthorized"}
        if int(row["until"]) <= now():
            with self.lock:
                self.conn.execute("UPDATE users SET token_hash = NULL WHERE name = ?", (row["name"],))
                self.conn.commit()
            return 402, {"ok": False, "error": "unpaid"}
        return 200, {"ok": True, "name": row["name"], "until": int(row["until"]), "product": row["product"] or ""}

    def module(self, header: str | None) -> tuple[int, dict | bytes, str]:
        row = self._by_token(header)
        if row is None:
            return 401, {"ok": False, "error": "unauthorized"}, ""
        if int(row["until"]) <= now():
            return 402, {"ok": False, "error": "unpaid"}, ""
        blob = self._module_bytes()
        if blob is None:
            return 404, {"ok": False, "error": "no_module"}, ""
        digest = hashlib.sha256(blob).hexdigest()
        return 200, blob, digest

    def _module_bytes(self) -> bytes | None:
        if not self.module_path.is_file():
            return None
        blob = self.module_path.read_bytes()
        if len(blob) < 64 or len(blob) > MAX_MODULE or not blob.startswith(b"MZ"):
            return None
        return blob

    def grant(self, name: str, days: int, product: str = "full") -> bool:
        if not self._name_ok(name) or days not in ALLOWED_DAYS or product not in PRODUCT_DAYS:
            return False
        with self.lock:
            row = self._user(name)
            if row is None:
                return False
            base = max(now(), int(row["until"]))
            until = base + days * 86400
            self.conn.execute(
                "UPDATE users SET until = ?, product = ? WHERE name = ?",
                (until, product, name),
            )
            self.conn.commit()
        return True

    def revoke(self, name: str) -> bool:
        with self.lock:
            cur = self.conn.execute(
                "UPDATE users SET until = 0, token_hash = NULL WHERE name = ?",
                (name,),
            )
            self.conn.commit()
            return cur.rowcount > 0

    def tilda(self, name: str, product: str) -> str:
        days = PRODUCT_DAYS.get(product)
        if days is None:
            return "bad_product"
        if self.grant(name, days, product):
            return "granted"
        return "no_user"


def read_body(handler: BaseHTTPRequestHandler, limit: int) -> bytes:
    raw_len = handler.headers.get("Content-Length", "0")
    try:
        length = int(raw_len)
    except ValueError:
        return b""
    if length < 0 or length > limit:
        return b""
    return handler.rfile.read(length)


def json_body(handler: BaseHTTPRequestHandler) -> dict | None:
    raw = read_body(handler, MAX_JSON)
    if not raw:
        return {}
    try:
        value = json.loads(raw.decode("utf-8"))
    except (UnicodeError, json.JSONDecodeError):
        return None
    return value if isinstance(value, dict) else None


class Handler(BaseHTTPRequestHandler):
    gate: Gate
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt: str, *args) -> None:
        text = fmt % args
        marker = "/v1/tilda/"
        at = text.find(marker)
        if at != -1:
            text = text[: at + len(marker)] + "***"
        sys.stderr.write("gate %s\n" % text)

    def _json(self, status: int, payload: dict) -> None:
        raw = json.dumps(payload, ensure_ascii=True, separators=(",", ":")).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(raw)

    def _bytes(self, blob: bytes, digest: str) -> None:
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(blob)))
        self.send_header("X-Module-Sha256", digest)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(blob)

    def _path(self) -> str:
        return urllib.parse.urlsplit(self.path).path

    def do_POST(self) -> None:  # noqa: N802
        path = self._path()
        if path == "/v1/register":
            body = json_body(self)
            if body is None:
                self._json(400, {"ok": False, "error": "bad_json"})
                return
            status, payload = self.gate.register(str(body.get("name", "")), body.get("password", ""))
            self._json(status, payload)
            return
        if path == "/v1/login":
            body = json_body(self)
            if body is None:
                self._json(400, {"ok": False, "error": "bad_json"})
                return
            status, payload = self.gate.login(
                str(body.get("name", "")),
                body.get("password", ""),
                str(body.get("hwid", "")),
                self.client_address[0],
            )
            self._json(status, payload)
            return
        if path == "/v1/heartbeat":
            status, payload = self.gate.heartbeat(self.headers.get("Authorization"))
            self._json(status, payload)
            return
        prefix = "/v1/tilda/"
        if path.startswith(prefix):
            given = path[len(prefix):]
            if not hmac.compare_digest(given, self.gate.secret()):
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            raw = read_body(self, MAX_FORM)
            fields = urllib.parse.parse_qs(raw.decode("utf-8", errors="replace"), keep_blank_values=False)
            name = ""
            for key in ("name", "Name", "login"):
                if key in fields and fields[key]:
                    name = fields[key][0].strip()
                    break
            product = ""
            for key in ("product", "Product", "plan", "Plan"):
                if key in fields and fields[key]:
                    product = fields[key][0].strip().lower()
                    break
            result = self.gate.tilda(name, product)
            sys.stderr.write("gate tilda %s %s\n" % (name, result))
            body = b"ok"
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self._json(404, {"ok": False, "error": "not_found"})

    def do_GET(self) -> None:  # noqa: N802
        if self._path() == "/v1/module":
            status, payload, digest = self.gate.module(self.headers.get("Authorization"))
            if status == 200 and isinstance(payload, bytes):
                self._bytes(payload, digest)
                return
            self._json(status, payload if isinstance(payload, dict) else {"ok": False, "error": "no_module"})
            return
        if self._path() == "/v1/health":
            self._json(200, {"ok": True})
            return
        self._json(404, {"ok": False, "error": "not_found"})


def serve(gate: Gate, host: str, port: int) -> ThreadingHTTPServer:
    Handler.gate = gate
    httpd = ThreadingHTTPServer((host, port), Handler)
    return httpd


def copy_module(gate: Gate, source: Path) -> None:
    blob = source.read_bytes()
    if len(blob) < 64 or len(blob) > MAX_MODULE or not blob.startswith(b"MZ"):
        raise SystemExit("module is not a PE file (missing MZ, or size is outside 64 bytes .. 20 MB)")
    gate.module_path.write_bytes(blob)
    print(hashlib.sha256(blob).hexdigest())
    print(gate.module_path)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="larphop account gate")
    parser.add_argument("--data", default="data", help="directory for the database, secret and module")
    parser.add_argument("--rounds", type=int, default=200_000)
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("init")
    sub.add_parser("serve")
    grant = sub.add_parser("grant")
    grant.add_argument("name")
    grant.add_argument("days", type=int)
    revoke = sub.add_parser("revoke")
    revoke.add_argument("name")
    module = sub.add_parser("set-module")
    module.add_argument("path")
    args = parser.parse_args(argv)

    gate = Gate(Path(args.data), rounds=args.rounds)
    try:
        if args.cmd == "init":
            print("webhook https://YOUR_DOMAIN/v1/tilda/%s" % gate.secret())
            print("module file %s" % gate.module_path)
            print("listen with: python gate.py --data %s serve" % args.data)
            return 0
        if args.cmd == "grant":
            if not gate.grant(args.name, args.days):
                print("grant failed: user must already exist, days must be 7, 30, 90 or 365", file=sys.stderr)
                return 1
            print("granted")
            return 0
        if args.cmd == "revoke":
            if not gate.revoke(args.name):
                print("no such user", file=sys.stderr)
                return 1
            print("revoked")
            return 0
        if args.cmd == "set-module":
            copy_module(gate, Path(args.path))
            return 0
        host = "127.0.0.1"
        port = 8787
        import os
        host = os.environ.get("GATE_BIND", host)
        port = int(os.environ.get("GATE_PORT", str(port)))
        httpd = serve(gate, host, port)
        print("gate http://%s:%s  webhook secret is in %s" % (host, port, gate.secret_path))
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            return 0
        return 0
    finally:
        gate.close()


if __name__ == "__main__":
    raise SystemExit(main())
