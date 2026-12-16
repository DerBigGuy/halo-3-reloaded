"""End-to-end local capture checks with no gameplay dependency."""
import tempfile
import unittest
from pathlib import Path
from recorder import FRAME, extract, incidents, metrics, frames


def sample(t,slot=1,epoch=1,mark=0):
    header = [epoch,380,3,-1,0,t,slot,100,0,mark]+[0]*22
    return FRAME.pack(*header,*([0]*100),1.,1.)


class RecorderTests(unittest.TestCase):
    def test_epoch_and_bookmarks(self):
        with tempfile.TemporaryDirectory() as d:
            path=Path(d)/"sample.frames"
            path.write_bytes(b"BOTFR001"+sample(8,epoch=2)+sample(8,mark=1)+sample(8,slot=2,mark=1)+sample(9))
            events=incidents(path)
            self.assertEqual(len(events),2)
            report=extract(path,events[0],Path(d))
            self.assertEqual([f["tick"] for f in report["tracks"]["1"]],[8,9])
            self.assertEqual(len(report["tracks"]["2"]),1)

    def test_truncated(self):
        with tempfile.TemporaryDirectory() as d:
            path=Path(d)/"partial.frames"
            path.write_bytes(b"BOTFR001"+sample(1)+sample(2)[:-1])
            self.assertEqual(len(list(frames(path))),1)
            path.write_bytes(b"BOTFR002")
            with self.assertRaises(ValueError):
                list(frames(path))

    def test_gaps(self):
        self.assertEqual(metrics([dict(tick=3,unit=1),dict(tick=7,unit=1),dict(tick=8,unit=2)]),{"gaps":2})


def verify_fixture(path):
    events=incidents(path)
    assert [e["tags"] for e in events]==[["bookmark 1"],["no progress"]]
    r=extract(path,events[0],path.parent)
    track=r["tracks"]["0"]
    assert len(track)==151 and track[90]["tick"]==100
    assert track[0]["route"]==(709,31) and track[0]["options"]==[(4,7,.25,7.25)]
    assert 100<r["metrics"]["pushing_ticks"]<150
    assert track[54]["state"]&128 and track[90]["state"]&256
    assert track[0]["forward"]==.75 and track[0]["pos"][2]>60
