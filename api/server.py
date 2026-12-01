"""Single-host verification service. Bind to loopback behind a TLS reverse proxy."""

import hashlib
import hmac
import json
import math
import os
import re
import sqlite3
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

NAMES = (
    "Urea",
    "Starch",
    "Detergent",
    "Nitrite",
    "Formalin",
    "Phosphate",
    "Boric acid",
    "Melamine",
    "Banned dyes",
    "Pesticides",
    "Blank",
    "Control",
    "pH / spoilage",
)
PANELS = ((4, 5, 3), (9,), (0, 1, 2, 7, 6), (6,), (3, 6, 8), (1, 8), (1, 4, 12))
FOODS = (
    "Raw meat / fish",
    "Fruit / vegetables",
    "Dairy",
    "Bakery / cereals",
    "Ready-to-eat",
    "Spices / powders",
    "Sauces / juices",
)


def validate(record, key):
    if not isinstance(record, dict) or not isinstance(key, str):
        raise ValueError("object and idempotency key required")
    for field in (
        "schema",
        "category",
        "batch_id",
        "expires_utc",
        "observed_utc",
        "profile_revision",
        "sensor_pid",
        "flag_mask",
    ):
        if type(record.get(field)) is not int:
            raise ValueError(field)
    cat, uid, lot = record["category"], record.get("strip_id"), record["batch_id"]
    if not 0 <= cat < 7 or not 0 < lot <= 0xFFFFFFFF or record["schema"] != 1:
        raise ValueError("category, lot or schema")
    if not isinstance(uid, str) or not re.fullmatch(
        r"(?:[0-9A-F]{8}|[0-9A-F]{14})", uid
    ):
        raise ValueError("strip ID")
    if record.get("id") != key or key != f"{lot:08X}-{uid}":
        raise ValueError("record identity")
    if not 0 < record["observed_utc"] < record["expires_utc"] <= 0xFFFFFFFF:
        raise ValueError("timestamp")
    if record["sensor_pid"] not in (0x26, 0x5640) or record["profile_revision"] <= 0:
        raise ValueError("calibration identity")
    flags = record["flag_mask"]
    if flags < 0 or flags & ~sum(1 << i for i in PANELS[cat]):
        raise ValueError("flags")
    findings = [n for i, n in enumerate(NAMES) if flags & (1 << i)]
    if (
        record.get("findings") != findings
        or record.get("food") != FOODS[cat]
        or record.get("result") != ("FAIL" if flags else "PASS")
    ):
        raise ValueError("inconsistent interpretation")
    dots = record.get("dots")
    if not isinstance(dots, list) or len(dots) != len(NAMES):
        raise ValueError("13 dots required")
    for dot, name in zip(dots, NAMES):
        if not isinstance(dot, dict) or dot.get("name") != name:
            raise ValueError("dot order")
        for light in ("white", "uv"):
            v = dot.get(light)
            if (
                not isinstance(v, list)
                or len(v) != 3
                or any(
                    type(x) not in (int, float)
                    or not 0 <= x <= 255
                    or not math.isfinite(x)
                    for x in v
                )
            ):
                raise ValueError("RGB values")


def store(db, record, key):
    validate(record, key)
    body = json.dumps(record, sort_keys=True, separators=(",", ":"), allow_nan=False)
    digest = hashlib.sha256(body.encode()).hexdigest()
    with db:
        db.execute(
            "CREATE TABLE IF NOT EXISTS reports(id TEXT PRIMARY KEY, digest TEXT, body TEXT)"
        )
        cur = db.execute(
            "INSERT OR IGNORE INTO reports VALUES(?,?,?)", (key, digest, body)
        )
        if cur.rowcount:
            return 201
        existing = db.execute(
            "SELECT digest FROM reports WHERE id=?", (key,)
        ).fetchone()
        return 200 if existing[0] == digest else 409


class Handler(BaseHTTPRequestHandler):
    def reply(self, status, data):
        payload = json.dumps(data).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def do_POST(self):
        if self.path != "/v1/results":
            return self.reply(404, {"error": "unknown endpoint"})
        if not hmac.compare_digest(
            self.headers.get("Authorization", "").encode(),
            ("Bearer " + self.server.api_token).encode(),
        ):
            return self.reply(401, {"error": "unauthorized"})
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 16384:
                return self.reply(413, {"error": "invalid body size"})
            item = json.loads(self.rfile.read(length))
            key = self.headers.get("Idempotency-Key")
            connection = sqlite3.connect(self.server.database)
            try:
                code = store(connection, item, key)
            finally:
                connection.close()
            self.reply(code, {"id": key, "stored": code in (200, 201)})
        except (ValueError, TypeError, RecursionError) as exc:
            self.reply(400, {"error": str(exc)})
        except sqlite3.Error:
            self.reply(503, {"error": "storage unavailable"})


if __name__ == "__main__":
    server = ThreadingHTTPServer(("127.0.0.1", int(os.getenv("PORT", "8080"))), Handler)
    server.api_token = os.environ["NUTRIGUARD_TOKEN"]
    if not server.api_token:
        raise SystemExit("Set NUTRIGUARD_TOKEN")
    server.database = os.getenv("NUTRIGUARD_DB", "reports.sqlite")
    server.serve_forever()
