"""Experimental BTCN2 public enrollment broker for a local Headscale server.

Runs on loopback behind a TLS reverse proxy. Publishes only single-use tagged
Headscale pre-auth keys. Anonymous requests are throttled and require the exact
V4 test network name. This is an initial integration prototype.
"""

import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
import ipaddress
import json
import os
import re
import sqlite3
import subprocess
import time
import uuid


DATABASE = os.environ.get("BTCN2_ENROLL_DB", "btcn2-enrollment.sqlite3")
HEADSCALE = os.environ.get("BTCN2_HEADSCALE_BIN", "headscale")
PORT = int(os.environ.get("BTCN2_ENROLL_PORT", "8088"))
NETWORK = "BTCN2-V4-PRIVATE-REGTEST"
KEY_PATTERN = re.compile(r"(?:tskey-|hskey-)[A-Za-z0-9_-]{10,512}")


def open_database():
    connection = sqlite3.connect(DATABASE)
    connection.execute("CREATE TABLE IF NOT EXISTS requests "
                       "(ip_hash TEXT NOT NULL, install_id TEXT NOT NULL, created INTEGER NOT NULL)")
    connection.execute("CREATE INDEX IF NOT EXISTS idx_request_ip ON requests(ip_hash, created)")
    connection.execute("CREATE INDEX IF NOT EXISTS idx_request_install ON requests(install_id, created)")
    connection.commit()
    return connection


class Handler(BaseHTTPRequestHandler):
    def respond(self, code, payload, extra_headers=None):
        encoded = json.dumps(payload, separators=(",", ":")).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(encoded)))
        for name, value in (extra_headers or {}).items():
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(encoded)

    def do_GET(self):
        if self.path == "/health":
            self.respond(200, {"status": "ok", "network": NETWORK})
        else:
            self.respond(404, {"error": "not_found"})

    def do_POST(self):
        if self.path != "/v1/enroll":
            self.respond(404, {"error": "not_found"})
            return
        if self.headers.get("Content-Type", "").split(";", 1)[0].lower() != "application/json":
            self.respond(415, {"error": "json_required"})
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 1 <= length <= 512:
                self.respond(413, {"error": "invalid_body_size"})
                return
            request = json.loads(self.rfile.read(length).decode("utf-8"))
            install_id = str(uuid.UUID(request["install_id"]))
            if request.get("network") != NETWORK:
                self.respond(400, {"error": "unsupported_network"})
                return
            # nginx must overwrite X-Real-IP with $remote_addr.
            raw_ip = self.headers.get("X-Real-IP", self.client_address[0])
            address = str(ipaddress.ip_address(raw_ip))
        except (KeyError, ValueError, TypeError, UnicodeDecodeError, json.JSONDecodeError):
            self.respond(400, {"error": "bad_request"})
            return

        now = int(time.time())
        # Avoid persisting clients' raw public IPs in the enrollment database.
        ip_hash = hashlib.sha256(address.encode("ascii")).hexdigest()
        with open_database() as connection:
            connection.execute("DELETE FROM requests WHERE created < ?", (now - 86400,))
            ip_count = connection.execute(
                "SELECT COUNT(*) FROM requests WHERE ip_hash=? AND created>?",
                (ip_hash, now - 3600),
            ).fetchone()[0]
            install_count = connection.execute(
                "SELECT COUNT(*) FROM requests WHERE install_id=? AND created>?",
                (install_id, now - 600),
            ).fetchone()[0]
            if ip_count >= 5 or install_count >= 2:
                self.respond(429, {"error": "rate_limited"}, {"Retry-After": "600"})
                return
            # Reserve before calling Headscale so repeated failures are bounded.
            connection.execute(
                "INSERT INTO requests(ip_hash, install_id, created) VALUES (?, ?, ?)",
                (ip_hash, install_id, now),
            )

        try:
            result = subprocess.run(
                [HEADSCALE, "preauthkeys", "create", "--tags", "tag:btcn2-miner",
                 "--expiration", "10m"],
                check=True, capture_output=True, text=True, timeout=15,
            )
            match = KEY_PATTERN.search(result.stdout)
            if not match:
                raise RuntimeError("Headscale returned no key")
            self.respond(200, {"auth_key": match.group(0)})
        except (subprocess.CalledProcessError, subprocess.TimeoutExpired, OSError, RuntimeError):
            self.respond(503, {"error": "enrollment_unavailable"}, {"Retry-After": "60"})


if __name__ == "__main__":
    open_database().close()
    # Bind only to loopback. Publish HTTPS via an explicitly configured proxy.
    HTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
