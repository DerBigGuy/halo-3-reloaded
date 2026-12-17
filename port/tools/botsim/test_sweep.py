import unittest
from sweep import choose,score


class SweepTests(unittest.TestCase):
    def test_no_regression(self):
        self.assertEqual(score([0,10],[10,13]),(1,-3))
        for new in ([10,14],[10,0],[10,-3]):
            self.assertIsNone(score([0,10],new))
        self.assertIsNone(score([0,0],[10,-3]))

    def test_select_before_validation(self):
        old=[0]*10
        winner=[12,12]+[0]*8
        runner=[12,0,0]+[12]*7
        self.assertIsNone(choose(4,old+winner+runner+old))
        self.assertEqual(choose(3,old+runner)["rescues"],7)
        self.assertIsNone(choose(0,[1,2,3]))
