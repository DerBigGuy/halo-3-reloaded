"""Static geometry and result-accounting checks. No game installation needed."""
import io
import math
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

import collision_audit as audit
from collision_map import faces, page_slice


class CollisionChecks(unittest.TestCase):
    def test_deflate_subrange(self):
        data=bytes(range(256))*1500
        codec=zlib.compressobj(wbits=-15)
        blob=codec.compress(data)+codec.flush()
        for start,size in ((0,5),(131069,8),(262144,125),(len(data)-3,3)):
            buf=io.BytesIO(b"prefix"+blob)
            self.assertEqual(page_slice(buf,6,len(blob),len(data),0,start,size),data[start:start+size])
        self.assertEqual(page_slice(io.BytesIO(data),0,len(data),len(data),-1,15,20),data[15:35])
        with self.assertRaises(ValueError):
            page_slice(io.BytesIO(blob),0,len(blob),len(data),0,len(data),1)
        with self.assertRaises(ValueError):
            page_slice(io.BytesIO(blob[:20]),0,len(blob),len(data),0,len(data)-1,1)

    def triangle(self):
        block=bytearray(96)
        for i,p in enumerate(((0,0,0),(1,0,0),(0,1,0))):
            struct.pack_into(">3f",block,48+16*i,*p)
            if i==1:
                edge=(2,1,65535,2,65535,0)
            else:
                edge=(i,(i+1)%3,(i+1)%3,65535,0,65535)
            struct.pack_into(">6H",block,12+i*12,*edge)
        return block,((0,1),(12,3),(48,3))

    def test_orientation_and_instance(self):
        page,rows=self.triangle()
        transform=(2,0,1,0,-1,0,0,0,0,1,7,8,9)
        self.assertEqual(list(faces(page,rows,transform)),[[(7,8,9),(7,10,9),(5,8,9)]])
        self.assertEqual(list(faces(page,rows,None,(2,2,2,4,4,4))),[])

    def test_broken_geometry_never_becomes_clear_ground(self):
        for location,fmt,value in ((2,">H",3),(12,">H",99),(48,">f",math.nan),(48,">f",math.inf)):
            page,rows=self.triangle()
            struct.pack_into(fmt,page,location,value)
            with self.assertRaises(ValueError):
                list(faces(page,rows,None))

    def fixture(self, suffix=""):
        work=tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        log=Path(work.name)/"check.txt"
        log.write_text("scan 4 3 2 1 2 100 12 1 0 0\n"
                       "lane 1 0 1 0 0 0 0 2 0 1 1 1.5 0 0\n"
                       "check 1 ok ok ok\n"+suffix, encoding="utf8")
        return log

    def test_exact_comparison_and_duplicate_detection(self):
        self.assertEqual(audit.repeat_input(self.fixture()),"L1\n0 1 0 0 0 0 0 2 0 1 1 1.5\n")
        for extra in ("check 1 ok ok ok","check 2 ok ok","inactive 2","scan 4 3 2 1 2 100 12 1 0 0"):
            with self.assertRaises(ValueError):
                audit.summarize(self.fixture(extra))

    def test_control_requires_matched_endpoints_and_no_lane(self):
        before="pair 0 1 1 0 0 1 base 0 0 stalled 150 0 0 12 0 0 0 0 2 0 0 0 0\n"
        after="pair 0 1 1 1 0 1 direct 1 1 arrived 60 1 1 0 0 0 0 0 2 0 0 2 0\n"
        matched=self.fixture(before+after)
        self.assertEqual(audit.summarize(matched)["pairs"]["comparison"],{"gain":1})
        self.assertEqual(audit.pair_input(matched),{(0,1):(1,"0 0 0 0 2 0".split())})
        for row in (before,after,before+before,before+after.replace("0 2","1 2",1),
                    before+after.replace("direct 1","direct 2"),before.replace("base 0 0","direct 1 1")+after,
                    before+after.replace("2 0 0","nan 0 0"),before+after.replace("direct 1","base 1")):
            with self.assertRaises(ValueError):
                audit.summarize(self.fixture(row))

    def test_contact_accounting_separates_first_landings_and_scrapes(self):
        self.assertNotIn("first_clean",audit.summarize(self.fixture()))
        result=audit.summarize(self.fixture("contacts 1 5\n"))
        self.assertEqual(result["first_clean"],1)
        self.assertEqual(result["passed_all"],1)
        self.assertEqual(result["clean_all"],0)
        for extra in ("contacts 1 8","contacts 2 1","contacts 1 0\ncontacts 1 1"):
            with self.assertRaises(ValueError):
                audit.summarize(self.fixture(extra))

    def test_totals_verify_raw_rows_and_retain_failures(self):
        import json
        raw=self.fixture("contacts 1 3\n")
        log=raw.with_name("520.txt")
        raw.rename(log)
        saved=audit.summarize(log)
        saved["source"]="fixture"
        folder=log.parent
        summary=folder/"summary.json"
        summary.write_text(json.dumps({"520":saved}),encoding="utf8")
        result=audit.report(folder)
        self.assertEqual(result["approaches"],3)
        self.assertEqual(result["first_clean"],1)
        for kw in (dict(maps="all"),dict(require_journeys=True),dict(require_pairs=True)):
            with self.assertRaises(ValueError):
                audit.report(folder,**kw)
        saved["checks"]["ok"]=2
        with self.assertRaises(ValueError):
            audit.totals({520:saved})
        summary.write_text(json.dumps({"520":saved}),encoding="utf8")
        with self.assertRaises(ValueError):
            audit.report(folder)

    def test_opening_needs_body_clearance_both_directions(self):
        a=[-1.7,2.46,-8.3]
        b=[-1.5,4.85,-8.]
        self.assertTrue(audit.through_opening(dict(launch=a,landing=b)))
        self.assertTrue(audit.through_opening(dict(launch=b,landing=a)))
        for bad in ((-1.7,4.5,-8),(-.80,4.85,-8),(-2.3,4.85,-8)):
            self.assertFalse(audit.through_opening(dict(launch=a,landing=bad)))

    def test_journey_requires_floor_use_jump_advance_and_endpoint(self):
        rows="path 0 1 0 -1\npath 0 1 1 1 0:0 1:1\n"
        for i in range(9):
            rows+=f"floor_path 0 1 {i} 16 2\ntrial 0 1 {i} arrived 120 1 1 0 0 0 0 0 2 0 0 5 0\n"
        runs=[((0,0,0),(0,5,0))]
        audit.verify_journeys(audit.summarize(self.fixture(rows)),runs)
        for a,b in (("120 1 1","120 2 1"),("120 1 1","120 1 0"),("5 0\n","3 0\n"),
                    ("0 1 7 arrived","0 1 3 arrived"),("1:1","1:0"),("16 2","0 0")):
            with self.assertRaises(ValueError):
                audit.verify_journeys(audit.summarize(self.fixture(rows.replace(a,b,1))),runs)


if __name__=="__main__":
    unittest.main()
