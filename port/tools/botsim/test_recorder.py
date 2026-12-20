"""End-to-end local capture checks with no gameplay dependency."""
import tempfile
import unittest
from pathlib import Path
from recorder import FRAME, VIEW, extract, incidents, metrics, frames, decode


def sample(t,slot=1,epoch=1,mark=0):
    header = [epoch,380,3,-1,0,t,slot,100,0,mark]+[0]*22
    return FRAME.pack(*header,*([0]*100),1.,1.)


class RecorderTests(unittest.TestCase):
    def test_three_layers(self):
        row=FRAME.unpack(sample(1))
        f=decode(dict(length=0,count=0,state=1|((1+2*16+7*256+4096)<<16)),row)
        self.assertEqual(f["layers"],dict(strategy="apply pressure",method="flank",
                         paused=True,revision="interrupted"))
        self.assertNotIn("layers",decode(dict(length=0,count=0,state=8191),row))

    def test_view_preserves_traits_and_filters_contacts(self):
        base=FRAME.unpack(sample(1))
        contacts=[(4,5,6,0,1,0),(3,2,1,601,2,0),(3,4,5,21,4,0)]+[(0,0,0,0,0,0)]*13
        raw=VIEW.pack(*base,1,2,3,.5,.25,*sum(contacts,()),4,3,2,.2,1,-1)
        self.assertEqual(len(raw),812)
        f=decode(dict(length=0,count=0),VIEW.unpack(raw))
        self.assertEqual([c["source"] for c in f["contacts"]],["Sight","Tracker"])
        self.assertEqual(f["approach"],(1,-1))
        self.assertEqual((f["speed_trait"],f["gravity_trait"]),(1,1))
        self.assertNotIn("contacts",decode(dict(length=0,count=0),base))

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
            path.write_bytes(b"BOTFR999")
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
    assert track[0]["eye"]==(1,2,3) and track[0]["view_yaw"]==.5
    assert track[0]["contacts"]==[dict(slot=3,pos=(4,5,6),age=42,source="Sound")]
