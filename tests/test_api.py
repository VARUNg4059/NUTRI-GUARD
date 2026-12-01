import sqlite3
import unittest
from api.server import NAMES, store


class VerificationTests(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.key = "00000001-11223344"
        self.record = dict(
            schema=1,
            id=self.key,
            strip_id="11223344",
            batch_id=1,
            category=2,
            food="Dairy",
            expires_utc=200,
            observed_utc=100,
            sensor_pid=38,
            profile_revision=1,
            flag_mask=0,
            result="PASS",
            findings=[],
            dots=[dict(name=n, white=[1, 2, 3], uv=[0, 1, 0]) for n in NAMES],
        )

    def test_retry(self):
        self.assertEqual(store(self.db, self.record, self.key), 201)
        self.assertEqual(store(self.db, self.record, self.key), 200)
        self.record["observed_utc"] = 101
        self.assertEqual(store(self.db, self.record, self.key), 409)

    def test_wrong_panel(self):
        self.record["flag_mask"] = 1 << 9
        with self.assertRaises(ValueError):
            store(self.db, self.record, self.key)

    def test_invalid_roi_payload(self):
        self.record["dots"][3]["white"][0] = float("nan")
        with self.assertRaises(ValueError):
            store(self.db, self.record, self.key)

    def test_conflicting_findings(self):
        self.record["findings"] = ["Urea"]
        with self.assertRaises(ValueError):
            store(self.db, self.record, self.key)


class EndpointTests(unittest.TestCase):
    def test_post_and_replay(self):
        import http.client
        import json
        import tempfile
        import threading
        from http.server import ThreadingHTTPServer
        from pathlib import Path
        from api.server import Handler

        with (
            tempfile.TemporaryDirectory() as tmp,
            ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server,
        ):
            server.api_token = "test-only-token"
            server.database = str(Path(tmp) / "results.sqlite")
            worker = threading.Thread(target=server.serve_forever, daemon=True)
            worker.start()
            try:
                fixture = VerificationTests()
                fixture.setUp()
                fixture.doCleanups()
                body = json.dumps(fixture.record)
                conn = http.client.HTTPConnection(*server.server_address, timeout=2)
                headers = {
                    "Idempotency-Key": fixture.key,
                    "Content-Type": "application/json",
                }
                for expected in (401, 201, 200):
                    conn.request("POST", "/v1/results", body, headers=headers)
                    resp = conn.getresponse()
                    self.assertEqual(resp.status, expected)
                    data = json.loads(resp.read())
                    if expected in (200, 201):
                        self.assertEqual(data, {"id": fixture.key, "stored": True})
                    headers["Authorization"] = "Bearer test-only-token"
                conn.close()
            finally:
                server.shutdown()
                worker.join()
