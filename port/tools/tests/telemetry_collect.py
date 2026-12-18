"""Serial, synthetic spool tests. Stub Linux advisory locking on Windows."""
import io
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
from telemetry_sender import send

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
        assert collect(archive, io.BytesIO(raw+b"[]\n"), receipt) == (3, 14)
    send(root, io.BytesIO(receipt.getvalue()), io.BytesIO())
    assert not rec.exists() and not meta.exists() and not list((root/"pending").glob("*.ndjson"))
    assert (archive/"recordings/test.rec.gz").read_bytes() == b"test-data"
print("Verified spool, disconnect, corruption and retry checks passed")
