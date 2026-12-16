import unittest
from calibrate import estimate, candidate, fit


class CalibrationTests(unittest.TestCase):
    def arc(self):
        for i in range(31):
            t=i/30
            yield dict(epoch=1,unit=3,slot=4,map=380,layout=42,gravity_trait=1,
                       kind=1,phase=2,tick=i,pos=(2*t,0,2*t-2*t*t),state=int(i in (0,30)),reasons=0)

    def test_known_acceleration(self):
        self.assertAlmostEqual(estimate(self.arc())["gravity_by_map"][380][0],4.)

    def test_contacts_and_gaps(self):
        rows=list(self.arc())
        rows[15]["state"]=32
        self.assertFalse(estimate(rows)["gravity_by_map"])
        rows=list(self.arc())
        rows.pop(15)
        self.assertFalse(estimate(rows)["gravity_by_map"])
        self.assertIsNone(fit([(0,0,0)]*30))

    def test_target_is_excluded(self):
        r={"gravity_by_map":{"380":[4.6]*30,"320":[4.1]*5}}
        with self.assertRaises(ValueError):
            candidate(r,380,4.17)
        r["gravity_by_map"]["580"]=[4.2]*5
        self.assertAlmostEqual(candidate(r,380,4.17),4.15)
