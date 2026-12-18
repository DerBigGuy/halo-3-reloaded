"""Serial, synthetic spool tests. Stub Linux advisory locking on Windows."""
import io
import json
import gzip
import hashlib
import os
import sys
import tempfile
import time
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
if os.name == "nt":
    sys.modules["fcntl"] = SimpleNamespace(flock=lambda *a: None, LOCK_EX=1, LOCK_NB=2)
from telemetry_collect import collect
from telemetry_sender import send, inventory

with tempfile.TemporaryDirectory() as folder:
    root = Path(folder).resolve()
    archive = root / "archive"
    archive.mkdir()
    for d in ["summaries", "recordings"]:
        (root / d).mkdir()
    summary = root / "summaries/m10_e2.ndjson"
    summary.write_bytes(b"{}\n")
    meta = root / "recordings/test.meta.json"
    meta.write_bytes(b"{}")
    os.utime(meta, (time.time()-30,)*2)
    rec = root / "recordings/test.rec.gz"
    rec.write_bytes(b"test-data")
    (root / "diagnostics").mkdir()
    page = b"H3DX" + bytes(32764)
    name = hashlib.sha256(page).hexdigest() + ".h3d.gz"
    compressed = gzip.compress(page)
    (root / "diagnostics" / name).write_bytes(compressed)
    data = io.BytesIO()
    try:
        send(root, io.BytesIO(), data)
    except IOError:
        pass
    else:
        raise AssertionError("removed files without receipt")
    assert rec.exists() and meta.exists()
    raw = data.getvalue()
    for bad in [raw[:-1], raw[:-1]+b"!"]:
        receipt = io.BytesIO()
        try:
            collect(archive, io.BytesIO(bad), receipt)
        except IOError:
            pass
        else:
            raise AssertionError("accepted bad transfer")
        assert not receipt.getvalue()
    for _ in range(2):
        receipt = io.BytesIO()
        assert collect(archive, io.BytesIO(raw+b"[]\n"), receipt) == (4, 14 + len(compressed))
    assert inventory(root)["remaining"] == 4
    digest = receipt.getvalue().strip().decode()
    ledger = archive / "receipts" / (digest + ".json")
    original = ledger.read_bytes()
    ledger.write_bytes(b"broken")
    try:
        bad_ack = io.BytesIO()
        collect(archive, io.BytesIO(raw+b"[]\n"), bad_ack)
    except IOError as e:
        assert "receipt conflict" in str(e)
    else:
        raise AssertionError("accepted bad ledger")
    assert not bad_ack.getvalue()
    ledger.write_bytes(original)
    try:
        send(root, io.BytesIO(b"0"*64 + b"\n"), io.BytesIO(), report=True)
    except IOError as e:
        assert "receipt missing" in str(e)
    else:
        raise AssertionError("deleted after stale acknowledgement")
    assert inventory(root)["remaining"] == 4
    confirmation = io.BytesIO()
    send(root, io.BytesIO(receipt.getvalue()), confirmation, report=True)
    status = json.loads(confirmation.getvalue().splitlines()[-1])
    assert status == {"removed": 4, "remaining": 0, "bytes": 0, "oldest_sec": 0}
    assert not rec.exists() and not meta.exists() and not list((root/"pending").glob("*.ndjson"))
    assert (archive/"recordings/test.rec.gz").read_bytes() == b"test-data"
    assert (archive / "diagnostics" / name).read_bytes() == compressed
    assert not (root / "diagnostics" / name).exists()
    # A partially uploaded recording must remain visible in the backlog.
    rec.write_bytes(b"pending")
    event = io.BytesIO()
    send(root, io.BytesIO(), event, report=True)
    status = json.loads(event.getvalue().splitlines()[-1])
    assert status["removed"] == 0 and status["remaining"] == 1 and status["bytes"] == 7
    assert rec.exists()
    # Exercise the handshake over multiple batches with a changing source.
    for i in range(101):
        (root / "pending" / f"m1_e2_{i:032x}.ndjson").write_bytes(b"{}\n")
    class Receiver(io.BytesIO):
        def __init__(self, change=None):
            super().__init__()
            self.receipts = 0
            self.change = change
        def readline(self, *unused):
            reply = io.BytesIO()
            batch = self.getvalue()
            self.seek(0)
            self.truncate()
            count, _ = collect(archive, io.BytesIO(batch+b"[]\n"), reply)
            assert 1 <= count <= 100
            self.receipts += 1
            if self.change:
                self.change(json.loads(batch.splitlines()[0])[0][1])
            return reply.getvalue()
    def change(name):
        (root / "pending" / name).write_bytes(b"changed")
    changed = Receiver(change)
    try:
        send(root, changed, changed, report=True)
    except IOError as e:
        assert "source changed" in str(e)
    else:
        raise AssertionError("deleted mutated source")
    assert inventory(root)["remaining"] == 102
    for path in (root / "pending").glob("*.ndjson"):
        path.write_bytes(b"{}\n")
    success = Receiver()
    send(root, success, success, report=True)
    status = json.loads(success.getvalue().splitlines()[-1])
    assert success.receipts == 2 and status["removed"] == 101 and status["remaining"] == 1
print("Verified spool, disconnect, corruption, retry, conflict, deletion and backlog checks passed")
