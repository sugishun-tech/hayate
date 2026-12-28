"""Check API parity, buffered CLI I/O, model errors, and unknown readings."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import subprocess as sp
import tempfile
import unittest
from hayate import Analyzer

MODELS = ("swift", "balanced", "refine")
MODES = (*MODELS, "practical")
DOCS = ["", "東京で働いた。", "abc横浜３０分　猫🐈", "ァキラひらヴのー", "犬\tと\r犬", "  ", "未知𠮷野家",
        "αβ\0ガギ", "橋の端で箸を持つ。", "データサイエンティスト\u2028経験者募集", "は"*2000]

def run(mode, raw, *extra):
    return sp.run(["build/hayate", "-M", "models", "-m", mode, *extra],
                  input=raw, capture_output=True, check=True).stdout

def line(rows):
    fields = ["surface","lemma","pos","reading","ctype","cform"]
    return "".join("\t".join([r[f] for f in fields]+[str(int(r["unknown"]))])+"\n"
                   for r in rows)+"EOS\n"


class Learned(unittest.TestCase):
    def test_cli_batch_and_stream(self):
        raw="\n".join(DOCS).encode()
        with Analyzer(models="models") as a:
            for mode in MODES:
                with self.subTest(mode=mode):
                    words = [a.wakati(d,mode) for d in DOCS]
                    rows = a.batch(DOCS,mode=mode,threads=4)
                    self.assertEqual(words,[[r["surface"] for r in doc] for doc in rows])
                    self.assertEqual(rows,list(a.stream([raw[i:i+7] for i in range(0,len(raw),7)],mode)))
                    self.assertEqual(run(mode,raw), "".join(map(line,rows)).encode())
                    expected = "".join(" ".join(doc)+"\n" for doc in words).encode()
                    self.assertEqual(run(mode,raw,"-w"), expected)
                    self.assertEqual(run(mode+"-segment",raw+b"\n"), expected)
                    for d,doc in zip(DOCS,rows):
                        self.assertEqual(a.analyze(d,mode),doc)
                        self.assertEqual(a.cost,0)
                        self.assertEqual(a.analyze(d,mode+"-segment"),
                                         [{k:r[k] for k in ("start","end")} for r in doc])
                        for r in doc:
                            self.assertEqual(r["surface"].encode(),d.encode()[r["start"]:r["end"]])
                    with self.assertRaises(UnicodeError):
                        a.analyze(b"\xed\xbe\x80", mode)
                    with self.assertRaises(UnicodeError):
                        a.batch([DOCS[1],b"\xc0\x90"],mode=mode,threads=2)
            self.assertEqual(a.analyze("東京で働いた。","refine")[2]["lemma"],"働く")
            with ThreadPoolExecutor(max_workers=4) as pool:
                modes = list(MODES)*6
                self.assertEqual(list(pool.map(lambda m: a.analyze(DOCS[2],m),modes)),
                                 [a.analyze(DOCS[2],m) for m in modes])
        a.close()
        with self.assertRaises(RuntimeError):
            a.wakati("猫",mode="refine")

    def test_large_wakati(self):
        text="猫が東京で働いた。"*3600
        raw=text.encode()
        for mode in MODES:
            for flag in ("-w",):
                out=run(mode,raw+b"\n\n"+raw,flag)
                self.assertEqual(out.replace(b" ",b""),raw+b"\n\n"+raw+b"\n")
                self.assertEqual(run(mode,b"",flag),b"")
                with self.assertRaises(sp.CalledProcessError):
                    run(mode,b"\xe0\x80\x80",flag)

    def test_missing_and_corrupt(self):
        with tempfile.TemporaryDirectory() as tmp:
            t=Path(tmp)
            with Analyzer(models=tmp) as a:
                self.assertTrue(a.wakati("犬"))
                for mode in MODELS:
                    p=t/(mode+".bin")
                    p.write_bytes(b"bad model")
                    with self.assertRaises(ValueError):
                        a.wakati("犬",mode)
                    p.unlink()
                    p.symlink_to((Path("models")/p.name).resolve())
                    self.assertEqual(a.wakati("犬",mode),["犬"])
                    with self.assertRaises(ValueError):
                        a.analyze("犬",mode)
        with self.assertRaises(ValueError):
            Analyzer(models="foo\0bar")

if __name__=="__main__":
    unittest.main()
