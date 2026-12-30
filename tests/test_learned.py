"""Check API parity, buffered CLI I/O and model requirements."""
from pathlib import Path
import subprocess as sp
import tempfile
import unittest
from hayate import Analyzer


DOCS = ["", "東京で働いた。", "abc横浜３０分　猫🐈", "ァキラひらヴのー", "犬\tと\r犬", "  ", "未知𠮷野家",
        "αβ\0ガギ", "橋の端で箸を持つ。", "データサイエンティスト\u2028経験者募集", "は"*2000,
        "すもももももももものうち", "すももも桃も桃のうち。", "時給1,500円、夜勤なし"]


def run(raw, *extra):
    return sp.run(["build/hayate", "-M", "models", *extra],
                  input=raw, capture_output=True, check=True).stdout


def line(rows):
    fields = ["surface", "lemma", "pos", "reading", "ctype", "cform"]
    return "".join("\t".join([r[f] for f in fields] + [str(int(r["unknown"]))]) + "\n"
                   for r in rows) + "EOS\n"


class CLI(unittest.TestCase):
    def test_cli_batch_and_stream(self):
        raw = "\n".join(DOCS).encode()
        with Analyzer(models="models") as a:
            words = [a.wakati(d) for d in DOCS]
            rows = a.batch(DOCS, threads=4)
            self.assertEqual(words, [[r["surface"] for r in doc] for doc in rows])
            self.assertEqual(rows, list(a.stream(raw[i:i+7] for i in range(0, len(raw), 7))))
            self.assertEqual(run(raw), "".join(map(line, rows)).encode())
            expected = "".join(" ".join(doc)+"\n" for doc in words).encode()
            self.assertEqual(run(raw, "-w"), expected)
            self.assertEqual(run(raw+b"\n", "-w"), expected)
            for d, doc in zip(DOCS, rows):
                self.assertEqual(a.analyze(d), doc)
                for r in doc:
                    self.assertEqual(r["surface"].encode(), d.encode()[r["start"]:r["end"]])
            self.assertEqual(a.analyze("東京で働いた。")[2]["lemma"], "働く")

    def test_removed_cli_flags(self):
        for args in (("-m", "practical"), ("--mode", "full"), ("-d", "model.hyd")):
            with self.assertRaises(sp.CalledProcessError):
                run(b"x", *args)

    def test_large_input(self):
        text = "猫が東京で働いた。"*3600
        raw = text.encode()
        with Analyzer() as a:
            self.assertEqual(run(raw), line(a.analyze(text)).encode())
        out = run(raw+b"\n\n"+raw, "-w")
        self.assertEqual(out.replace(b" ", b""), raw+b"\n\n"+raw+b"\n")
        for args in ((), ("-w",)):
            self.assertEqual(run(b"", *args), b"")
            with self.assertRaises(sp.CalledProcessError):
                run(b"\xe0\x80\x80", *args)

    def test_missing_and_corrupt(self):
        for name, other in (("refine.bin", "tags.bin"), ("tags.bin", "refine.bin")):
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                (root/other).symlink_to((Path("models")/other).resolve())
                for state in ("missing", "corrupt"):
                    with self.subTest(name=name, state=state):
                        if state == "corrupt":
                            (root/name).write_bytes(b"bad model")
                        with self.assertRaises(ValueError):
                            Analyzer(models=root)
                        for args in ((), ("-w",)):
                            result = sp.run(["build/hayate", "-M", tmp, *args],
                                            input=b"input\n", capture_output=True)
                            self.assertNotEqual(result.returncode, 0)
                            self.assertFalse(result.stdout)
        with self.assertRaises(ValueError):
            Analyzer(models="foo\0bar")


if __name__ == "__main__":
    unittest.main()
