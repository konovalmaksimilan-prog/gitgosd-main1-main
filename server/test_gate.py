#!/usr/bin/env python3
"""Isolated checks for gate.py. No network beyond 127.0.0.1."""

from __future__ import annotations

import hashlib
import json
import os
import sys
import tempfile
import threading
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gate  # noqa: E402


def call(url: str, payload: dict | None = None, token: str | None = None, method: str = "POST", form: bytes | None = None):
    data = form if form is not None else (None if payload is None else json.dumps(payload).encode("utf-8"))
    req = urllib.request.Request(url, data=data, method=method)
    if form is not None:
        req.add_header("Content-Type", "application/x-www-form-urlencoded")
    elif payload is not None:
        req.add_header("Content-Type", "application/json")
    if token:
        req.add_header("Authorization", "Bearer " + token)
    try:
        with urllib.request.urlopen(req, timeout=5) as res:
            raw = res.read()
            sha = res.headers.get("X-Module-Sha256")
            if res.headers.get("Content-Type", "").startswith("application/json"):
                return res.status, json.loads(raw.decode("utf-8")), sha, raw
            return res.status, raw, sha, raw
    except urllib.error.HTTPError as exc:
        raw = exc.read()
        try:
            body = json.loads(raw.decode("utf-8"))
        except json.JSONDecodeError:
            body = raw
        return exc.code, body, exc.headers.get("X-Module-Sha256"), raw


def main() -> int:
    tmp = tempfile.TemporaryDirectory()
    data = Path(tmp.name)
    server = gate.Gate(data, rounds=1000)
    blob = b"MZ" + os.urandom(120)
    server.module_path.write_bytes(blob)
    secret = server.secret()
    httpd = gate.serve(server, "127.0.0.1", 0)
    port = httpd.server_address[1]
    thread = threading.Thread(target=httpd.serve_forever, daemon=True)
    thread.start()
    base = "http://127.0.0.1:%s" % port
    failed = 0

    def check(label: str, cond: bool) -> None:
        nonlocal failed
        if not cond:
            failed += 1
            print("FAIL", label)
        else:
            print("ok", label)

    try:
        status, body, _, _ = call(base + "/v1/register", {"name": "ab", "password": "secret1"})
        check("short name", status == 400 and body.get("error") == "bad_name")

        status, body, _, _ = call(base + "/v1/register", {"name": "maksim", "password": "short"})
        check("short password", status == 400 and body.get("error") == "short_password")

        status, body, _, _ = call(base + "/v1/register", {"name": "maksim", "password": "secret1"})
        check("register", status == 200 and body.get("created") is True)

        status, body, _, _ = call(base + "/v1/register", {"name": "maksim", "password": "secret1"})
        check("duplicate", status == 409 and body.get("error") == "exists")

        status, body, _, _ = call(base + "/v1/login", {"name": "maksim", "password": "secret1", "hwid": "pc"})
        check("unpaid", status == 402 and body.get("error") == "unpaid")

        status, body, _, _ = call(base + "/v1/login", {"name": "maksim", "password": "nope", "hwid": "pc"})
        check("bad password", status == 401 and body.get("error") == "bad_password")

        check("grant", server.grant("maksim", 30))

        status, body, _, _ = call(base + "/v1/login", {"name": "maksim", "password": "secret1", "hwid": "pc"})
        token_a = body.get("token", "")
        check("login", status == 200 and len(token_a) > 20 and body.get("until", 0) > gate.now() and body.get("product") == "full")

        status, second, _, _ = call(base + "/v1/login", {"name": "maksim", "password": "secret1", "hwid": "other"})
        token_b = second.get("token", "")
        check("second login", status == 200 and token_b and token_b != token_a)

        status, body, _, _ = call(base + "/v1/heartbeat", {}, token_a)
        check("old token dead", status == 401)

        status, body, _, _ = call(base + "/v1/heartbeat", {}, token_b)
        check("heartbeat", status == 200 and body.get("name") == "maksim")

        status, raw, sha, blob_out = call(base + "/v1/module", token=token_b, method="GET")
        check(
            "module",
            status == 200 and blob_out == blob and sha == hashlib.sha256(blob).hexdigest(),
        )

        status, body, _, _ = call(base + "/v1/module", token=token_a, method="GET")
        check("module rejects old token", status == 401)

        form = urllib.parse.urlencode({"Name": "maksim", "product": "bhop"}).encode("utf-8")
        status, raw, _, _ = call(base + "/v1/tilda/" + secret, form=form)
        check("tilda grant", status == 200 and raw == b"ok")
        status, body, _, _ = call(base + "/v1/login", {"name": "maksim", "password": "secret1", "hwid": "pc"})
        check("tilda product", status == 200 and body.get("product") == "bhop")

        status, raw, _, _ = call(base + "/v1/tilda/wrong-secret", form=form)
        check("tilda secret", status == 404)

        check("revoke", server.revoke("maksim"))
        status, body, _, _ = call(base + "/v1/heartbeat", {}, token_b)
        check("revoked session", status == 401)
    finally:
        httpd.shutdown()
        server.close()
        tmp.cleanup()

    if failed:
        print(failed, "failed")
        return 1
    print("all checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
