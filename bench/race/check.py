"""Synthetic consistency checks. No models or external corpora required."""
import random
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from compare import compare
from run import Token, checked_output, counts, examples, inspect, local_accuracy, paired, report, setup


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
        self.assertEqual(inspect(x,"full","jagger",["猫"])[0],inspect(y,"full","hayate",["猫"])[0])
        with self.assertRaises(ValueError):
            inspect(x,"full","jagger",["犬"])
        with self.assertRaises(ValueError):
            inspect(x,"full","jagger",["猫","猫"])
        with self.assertRaises(ValueError):
            inspect(x[:-4],"full","jagger",["猫"])
        self.assertEqual(inspect("甲 乙\n".encode(),"wakati","hayate",["甲　乙"])[1],[["甲","乙"]])

    def test_mecab(self):
        x = ("猫\t名詞,一般,*,*,*,*,猫,ネコ,ネコ\n"
             "abc\t名詞,一般,*,*,*,*,*\nEOS\n").encode()
        rows, words, _ = inspect(x,"full","mecab",["猫 abc"])
        self.assertEqual(words,[["猫","abc"]])
        self.assertEqual(rows[0],[token("猫",kana="ネコ"),token("abc",kana="*")])
        y = '働いた\t動詞,*,子音動詞カ行,タ形,働く,はたらいた,"a,b"\nEOS\n'.encode()
        expected = token("働いた","動詞","働く","はたらいた",("子音動詞カ行","タ形"))
        self.assertEqual(inspect(y,"full","mecab-juman",["働いた"])[0],[[expected]])
        with self.assertRaises(ValueError):
            inspect("猫\t名詞,猫\nEOS\n".encode(),"full","mecab",["猫"])
        cmds = {("mecab","wakati"):["split"],("mecab","full"):["tag"]}
        with patch("run.subprocess.check_output", side_effect=["猫a bc \n".encode(),x]):
            with self.assertRaisesRegex(ValueError,"segmentations differ"):
                checked_output(cmds,"猫abc\n".encode(),["猫abc"])

    def test_incompatible_tags(self):
        gold = [token("例")]
        tags = [counts(gold,gold)]
        spans = [counts(gold,gold,tags=False)]
        self.assertEqual(set(report(spans)), {"boundary","word","word_sentence"})
        scores = {"mecab-juman":tags,"mecab":spans,"hayate":tags}
        d = paired(scores,[(0,1)],10)["differences"]
        self.assertEqual(set(d["mecab"]), {"boundary","word"})
        self.assertIn("joint",d["hayate"])
        scores = {"mecab":spans,"hayate":tags}
        self.assertEqual(set(paired(scores,[(0,1)],10)["differences"]["hayate"]), {"boundary","word"})

    def test_command_pair(self):
        a = SimpleNamespace(root=Path("unused"), engines=["mecab","mecab-juman","hayate"],
                            mecab="mecab",mecab_dic=Path("ipa"),mecab_juman=Path("juman"),
                            formats=("wakati","full"),
                            dataset="gold_holdout",cpu=2)
        with patch("run.shutil.which", return_value="/bin/mecab"), patch.dict("os.environ",HAYATE_MODELS="target"):
            _, cmds, files, _, sample = setup(a)
        self.assertEqual(sample.count(b"\n"),80)
        self.assertIn(Path("target/refine.bin"),files)
        for name, flag in [("mecab","-Owakati"), ("mecab-juman","-Owakati"), ("hayate","-w")]:
            self.assertEqual(cmds[name,"wakati"],cmds[name,"full"]+[flag])
        self.assertEqual(cmds["mecab","full"][-2:],["-d","ipa"])
        self.assertEqual(cmds["mecab-juman","full"][-2:],["-d","juman"])
        self.assertEqual(cmds["hayate","full"],["taskset","-c","2","build/hayate"])
        for f in ["ipa/sys.dic","juman/matrix.bin","build/hayate","target/tags.bin"]:
            self.assertIn(Path(f),files)

    def test_local_spaces(self):
        # Only a boundary within 乙丙 is scored. A full-width space is emitted
        # as a token by some analyzers and skipped by others.
        local, _ = examples("gold")
        text = "甲　乙丙"
        gold = local.index_tokens(text,[dict(surface=w) for w in "甲乙丙"])
        a = SimpleNamespace(dataset="gold",engines=["mecab"],bootstrap=0)
        with patch("run.examples",return_value=(local,[(None,text,gold)])):
            for words in [["甲","　","乙丙"],["甲","乙丙"]]:
                output = {("mecab","full"):[[token(w) for w in words]]}
                with patch("run.checked_output", return_value=({},output)):
                    r = local_accuracy(a,(text+"\n").encode(),{})["all"]["mecab"]
                self.assertEqual(r["boundary"]["gold"],1)
                self.assertEqual(r["boundary"]["pred"],0)
                self.assertEqual(r["word"]["tp"],1)
                self.assertAlmostEqual(r["word"]["f1"],.4)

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

    def test_unknown_engine_rejected(self):
        for name in ("practical", "unknown"):
            with self.assertRaisesRegex(ValueError,"Unknown engine"):
                setup(SimpleNamespace(engines=[name],root=Path("unused")))

    def test_matching_comparison(self):
        common = dict(dataset="test",sample_bytes=1000,sample_sha256="abc",cpu=2,
                      input_files=["test"],engines=["mecab","mecab-juman","jagger","hayate"],
                      files={"build/hayate":"1","model":"2"})
        accuracy = dict(common, task="accuracy",harness_sha256="h",outputs={},
                        all={"mecab":{"word":{"f1":.9}},
                             "mecab-juman":{"word":{"f1":.90},"joint":{"f1":.79}},
                             "jagger":{"word":{"f1":.92},"joint":{"f1":.83}},
                             "hayate":{"word":{"f1":.91},"joint":{"f1":.8}}})
        speed = dict(common, task="speed",harness_sha256="h",results={},
                     bytes_per_trial=1000000,copies=1000,rounds=3)
        for name,cmd,times in [("mecab",["mecab"],[3,1,4]),
                               ("mecab-juman",["mecab","-d","juman"],[3,3,4]),
                               ("jagger",["jagger","-m","kwdlc"],[2,4,4]),
                               ("hayate",["build/hayate"],[1,2,2])]:
            for fmt in ("wakati","full"):
                label = name+"/"+fmt
                extra = ["-Owakati" if name.startswith("mecab") else "-w"] if fmt=="wakati" else []
                item = dict(argv=["taskset","-c","2"]+cmd+extra,output_sha256="ok")
                accuracy["outputs"][label] = item
                speed["results"][label] = dict(item,seconds=times)
        result = compare(accuracy,speed)
        delta = result["hayate_vs"]["mecab"]
        self.assertAlmostEqual(delta["word_f1_pp"],1.)
        self.assertNotIn("joint_f1_pp",delta)
        self.assertEqual(delta["full_ratio"],2.)
        self.assertEqual(result["engines"]["hayate"]["full_MB_s"],.5)
        self.assertEqual(result["goals"],dict(minimum=True,stretch=True))
        cpu = dict(common,helper_sha256="h",commands=accuracy["outputs"],rounds=3,
                   bytes_per_trial=1000000,copies=1000,
                   seconds=[{k:dict(wall=x["seconds"][i]) for k,x in speed["results"].items()}
                            for i in range(3)])
        self.assertEqual(compare(accuracy,cpu),result)
        for name,value in (("files",{"build/hayate":"changed"}),("files",{"model":"2"}),
                           ("sample_sha256","changed"),("cpu",1),("dataset","gold"),("rounds",8)):
            with self.assertRaises(ValueError):
                compare(accuracy,dict(speed,**{name:value}))
        for key,value in [("output_sha256","changed"),("argv",["build/hayate","-w"]),
                          ("seconds",[1,0,2]), ("seconds",[1,float("nan"),2])]:
            with patch.dict(speed["results"]["hayate/wakati"],{key:value}):
                with self.assertRaises(ValueError):
                    compare(accuracy,speed)
        with patch.dict(speed["results"]["jagger/full"], seconds=[1,2,2]):
            self.assertEqual(compare(accuracy,speed)["goals"],dict(minimum=True,stretch=False))
        with patch.dict(speed["results"]["mecab/wakati"], seconds=[1,2,4]):
            self.assertFalse(compare(accuracy,speed)["goals"]["minimum"])
        with patch.dict(accuracy["all"]["mecab-juman"]["joint"],f1=.8):
            self.assertEqual(compare(accuracy,speed)["goals"],dict(minimum=False,stretch=False))
        partial = dict(engines=["mecab","hayate"])
        self.assertIsNone(compare(dict(accuracy,**partial),dict(speed,**partial))["goals"]["stretch"])
        alternate = ["taskset","-c","2","build/hayate","-u","other"]
        with patch.dict(accuracy["outputs"]["hayate/full"],argv=alternate), \
             patch.dict(speed["results"]["hayate/full"],argv=alternate):
            with self.assertRaisesRegex(ValueError,"unmodified"):
                compare(accuracy,speed)


if __name__=="__main__":
    unittest.main()
