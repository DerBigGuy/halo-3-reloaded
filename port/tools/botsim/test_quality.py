"""Regression checks for audit denominators and exclusions."""
import unittest

from quality import attempts, score, metrics

HEADER="botsim MS map=380 engine=3 terrain=abc"
GRAPH={"links":{2:[3]},"specials":[(2,3,1)]}
TRIALS={"2-3":{"nominal":{"target":5,"tick":35,"status":"advanced"}}}


def event(t,k,a=2,b=3,p=1):
    return f"botsim E t={t} p={p} ev={k} a={a} b={b}"


class QualityTests(unittest.TestCase):
    def test_every_start_is_accounted_for(self):
        _,counts,samples=attempts([HEADER,
            event(1,"crossstart"),event(2,"crossland",1,1),
            event(3,"crossstart"),event(4,"crossstart"),event(5,"death"),
            event(6,"crossstart"),event(8,"crossland",1,99),
            event(9,"crossstart"),HEADER,event(20,"crossland",1,11)],1)
        report,rows=score(samples,counts,GRAPH,TRIALS)
        self.assertEqual(report["starts"],5)
        self.assertEqual(report["excluded"],dict(immediate=1,superseded=1,interrupted=1,
                                                  bad_duration=1,unfinished=1))
        self.assertEqual(rows,[])
        self.assertIsNone(report["metrics"]["agreement"])
        self.assertTrue(report["warnings"])

    def test_failures_are_counted_and_not_timed_as_landings(self):
        _,counts,samples=attempts([HEADER,event(1,"crossstart"),event(1,"crossfloor",4,5),
            event(2,"crossstart",p=2),event(2,"crossfloor",4,5,2),
            event(31,"crossland",1,30),event(53,"crossfail",1,2,2)],1)
        report,rows=score(samples,counts,GRAPH,TRIALS)
        self.assertEqual(rows[1]["elapsed"],51)
        m=report["metrics"]
        self.assertEqual((m["mixed_links"],m["advance_fail"],m["failure_recall"]),(1,1,0))
        self.assertEqual(m["median_signed_ticks"],5)
        self.assertEqual(m["agreement"],.5)

    def test_missing_and_mismatched_data(self):
        _,counts,samples=attempts([HEADER,event(1,"crossstart"),event(9,"crossland",1,8)],1)
        for model,why in [({},"not_probed"),(TRIALS,"floor_mismatch_or_missing")]:
            self.assertEqual(score(samples,counts,GRAPH,model)[0]["excluded"],{why:1})
        samples[0]["kind"]=3
        self.assertEqual(score(samples,counts,GRAPH,TRIALS)[0]["excluded"],{"kind_mismatch":1})
        with self.assertRaises(ValueError):
            attempts([HEADER],2)

    def test_link_weighting(self):
        def landing(source,ticks):
            return dict(source=source,target=3,recorded="land",predicted="advanced",
                        predicted_ticks=30,elapsed=ticks)
        result=metrics([landing(1,30)]*20+[landing(2,10)])
        self.assertEqual(result["median_abs_ticks"],10)
        self.assertEqual(result["p90_abs_ticks"],20)
        self.assertIsNone(result["failure_recall"])
