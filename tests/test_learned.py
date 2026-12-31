"""Check API parity, buffered CLI I/O and model requirements."""
from pathlib import Path
import struct
import subprocess as sp
import sys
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

    def test_training_bom_and_options(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            lex, train, output = (root/f for f in ("dict", "train.JAG", "tags.bin"))
            lex.write_text("犬,0,0,0,名詞,普通名詞,*,*,犬,いぬ,*\n", encoding="utf-8-sig")
            train.write_text("犬\t名詞,普通名詞,*,*,仔犬,こいぬ\n"*2 + "EOS\n", encoding="utf-8-sig")
            (root/"dev.JAG").write_bytes(train.read_bytes())
            work = root/"work"
            sp.run([sys.executable, "precision/train.py", root, "--work", work,
                    "-o", root/"refine.bin", "--epochs=1"], check=True, capture_output=True)
            # A BOM must not be a third code point in either training split.
            for split in ("train", "dev"):
                self.assertEqual((work/split).read_bytes(), struct.pack("<III2B", 2, ord("犬"), ord("犬"), 1, 1))
            # The lexicon must also have the same trie as the BOM-free CSV.
            clean = root/"plain"
            clean.write_bytes(lex.read_bytes()[3:])
            sp.run([sys.executable, "precision/lex.py", clean, root/"lex"], check=True, capture_output=True)
            self.assertEqual((root/"lex").read_bytes(), (work/"lex").read_bytes())
            command = [sys.executable, "tags/train.py", lex, train, output]
            sp.run([*command, "--depth=0", "--gain=0"], check=True, capture_output=True)
            model = output.read_bytes()
            with Analyzer(models=root) as a:
                self.assertEqual(a.analyze("犬")[0]["lemma"], "仔犬")
            for opt in ("--depth=-1", "--gain=nan", "--gain=inf", "--gain=-0.1"):
                with self.subTest(option=opt):
                    result = sp.run([*command, opt], capture_output=True)
                    self.assertEqual(result.returncode, 2)
                    self.assertIn(opt.split("=")[0].encode(), result.stderr)
                    self.assertEqual(output.read_bytes(), model)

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
