"""Synthetic consistency checks. No models or external corpora required."""
import random
import unittest
from run import Token, counts, inspect, paired, report


def token(word, pos="名詞", lemma=None, kana=None, form=("*","*")):
    return Token(word,pos,lemma or word,kana or word,*form)


class Check(unittest.TestCase):
    def test_hand_scored_counts(self):
        # Gold: [xy] [z] [t]. Candidate: [x] [y] [z] [t].
        gold = [token("xy"),token("z"),token("t")]
        hyp = [token("x"),token("y"),token("z"),token("t","動詞")]
        r=counts(gold,hyp)
        self.assertEqual(r["boundary"],(2,3,2))
        self.assertEqual(r["word"],(2,4,3))
        self.assertEqual(r["pos"],(1,4,3))
        self.assertEqual(r["joint"],(1,4,3))
        self.assertEqual(r["active_inflection"],(0,0,0))
        totals=report([r,counts(gold,gold)])
        self.assertAlmostEqual(totals["word"]["f1"],10/13)
        self.assertEqual(totals["joint_sentence"]["accuracy"],.5)

    def test_fields(self):
        gold=[token("見","動詞","見る","み",("母音動詞","未然形"))]
        pred=[token("見","動詞","見る","ミ",("母音動詞","連用形"))]
        r=counts(gold,pred)
        for k in ["word","reading","lemma","pos"]:
            self.assertEqual(r[k],(1,1,1))
        for k in ["joint","inflection","active_inflection","reading_raw"]:
            self.assertEqual(r[k],(0,1,1))

    def test_decoding(self):
        x="猫\t名詞,普通名詞,*,*,*,ねこ,*\nEOS\n".encode()
        y="猫\t猫\t名詞\tねこ\t*\t*\t0\nEOS\n".encode()
        self.assertEqual(inspect(x,"full",True,["猫"])[0],inspect(y,"full",False,["猫"])[0])
        with self.assertRaises(ValueError):
            inspect(x,"full",True,["犬"])
        with self.assertRaises(ValueError):
            inspect(x,"full",True,["猫","猫"])
        with self.assertRaises(ValueError):
            inspect(x[:-4],"full",True,["猫"])
        self.assertEqual(inspect("甲 乙\n".encode(),"wakati",False,["甲　乙"])[1],[["甲","乙"]])

    def test_overlap_with_random_span_reference(self):
        r=random.Random(86)
        abc="ab甲乙カナ𠮷🙂お"
        for _ in range(500):
            n=r.randrange(1,40)
            text="".join(r.choices(abc,k=n))
            boundaries=[{0,n}|{i for i in range(1,n) if r.randrange(2)} for _ in range(2)]
            spans=[list(zip(sorted(b),sorted(b)[1:])) for b in boundaries]
            refs,hyps=[[token(text[i:j]) for i,j in s] for s in spans]
            score=counts(refs,hyps)
            self.assertEqual(score["word"][0],len(set(spans[0])&set(spans[1])))
            self.assertEqual(score["boundary"][0],len(boundaries[0]&boundaries[1])-2)

    def test_document_bootstrap(self):
        gold=[token("xa"),token("b")]
        left=[counts(gold,[token("xab")])]
        right=[counts(gold,gold)]
        p=paired({"first":left*4,"second":right*4},[(0,1),(1,4)],100)
        self.assertEqual(p["differences"]["second"]["boundary"]["percentile_95"],[1.,1.])


if __name__=="__main__":
    unittest.main()
