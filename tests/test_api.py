"""Run with PYTHONPATH=python python3 tests/test_api.py after make."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
import unittest

from accuracy import MODES, PROBE, dataset, index_tokens, metrics, score
from hayate import Analyzer

HERE = Path(__file__).resolve().parent
MODEL = HERE.parent / "build/hayate.hyd"
SPACES = " \t\n\r\u3000\u00a0\u2001\u2028"
FIELDS = {"start", "end", "surface", "pos", "lemma", "reading", "ctype", "cform", "unknown"}


def examples(count):
    # Fixed seed and independent draws. Include kana combining marks, IVS, ZWJ and NUL.
    alphabet = ("庭にはもす京都国人参二万日日々食べ弁当行ったっ"
                "ッガパﾅﾆﾀﾞｶﾞー０９１５ｋＡabZ09C++#@._あ、。!?"
                "🙂🐾👩‍💻𠮷\u3099\U000e0100\u200d\x00ΩЁé"
                "\u007f\u0080\u07ff\u0800\ud7ff\ue000\uffff\U0010ffff" + SPACES)
    random = Random(20261228)
    for _ in range(count):
        yield "".join(random.choices(alphabet, k=random.randrange(56)))


def search_key(text):
    out = []
    for ch in text:
        if "！" <= ch <= "～":
            ch = chr(ord(ch) - 0xFEE0)
        out.append(ch.lower() if "A" <= ch <= "Z" else ch)
    return "".join(out)


class TestAnalyzer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.a = Analyzer(MODEL)

    @classmethod
    def tearDownClass(cls):
        cls.a.close()

    def test_standard(self):
        parts = ["すもも", "も", "もも", "も", "もも", "の", "うち"]
        self.assertEqual(self.a.wakati("".join(parts)), parts)
        self.assertEqual("".join(self.a.wakati(PROBE)), PROBE)
        first = self.a.analyze("食べました。")[0]
        self.assertEqual(first, dict(start=0, end=6, surface="食べ", lemma="食べる",
                                    pos="動詞", reading="タベ", ctype="一段",
                                    cform="連用形", unknown=False))
        self.assertTrue(self.a.analyze("Kewryomuna")[0]["unknown"])

    def test_search(self):
        rows = self.a.analyze("ｐＹＴＨＯＮ３ C++ １２３", mode="search")
        self.assertEqual([t["key"] for t in rows], ["python3", "c++", "123"])
        self.assertEqual(rows[0]["surface"], "ｐＹＴＨＯＮ３")
        rows = self.a.analyze("C#、Java C++。開発", mode="search")
        self.assertEqual([t["key"] for t in rows], ["c#", "、", "java", "c++", "。", "開発"])
        rows = self.a.analyze("Ｃ＃ Ｃ＋＋ ＰＹ＿３", mode="search")
        self.assertEqual([t["key"] for t in rows], ["c#", "c++", "py_3"])

    def test_gold_documents(self):
        for filename in ["gold.tsv", "gold_holdout.tsv"]:
            for _, text, _ in dataset(HERE / filename):
                with self.subTest(text=text):
                    exact = self.a.analyze(text, mode="exact")
                    cost = self.a.cost
                    full = self.a.analyze(text)
                    self.assertEqual(full, exact)
                    self.assertEqual(self.a.cost, cost)
                    self.assertEqual(self.a.wakati(text), [t["surface"] for t in exact])
                    self.assertEqual(self.a.cost, cost)

    def test_roundtrip_property(self):
        for text in ["", SPACES, "A\0B", "a" * 4097, "も" * 1023, *examples(250)]:
            raw = text.encode()
            for mode in MODES:
                with self.subTest(mode=mode, text=text[:64]):
                    rows = self.a.analyze(raw, mode=mode)
                    self.assertEqual(rows, self.a.analyze(text, mode=mode))
                    end = 0
                    pieces = []
                    for token in rows:
                        lo, hi = token["start"], token["end"]
                        self.assertTrue(end <= lo < hi <= len(raw))
                        self.assertTrue(all(c in SPACES for c in raw[end:lo].decode()))
                        word = raw[lo:hi].decode()
                        pieces.append(word)
                        if mode in ("segment", "point"):
                            self.assertEqual(set(token), {"start", "end"})
                        else:
                            self.assertEqual(token["surface"], word)
                            self.assertIs(type(token["unknown"]), bool)
                            self.assertEqual(set(token), FIELDS | ({"key"} if mode == "search" else set()))
                            if mode == "search":
                                self.assertEqual(token["key"], search_key(word))
                        end = hi
                    self.assertEqual("".join(pieces), "".join(c for c in text if c not in SPACES))

    def test_batch_order(self):
        docs = ["", "猫", b"x\0y", *examples(24)]
        for mode in MODES:
            self.assertEqual(self.a.batch([], mode=mode), [])
            expected = [self.a.analyze(t, mode=mode) for t in docs]
            for threads in (1, 2, 4):
                self.assertEqual(self.a.batch(iter(docs), threads=threads, mode=mode), expected)
        self.assertEqual(self.a.batch(["犬"], threads=8), [self.a.analyze("犬")])

    def test_shared_analyzer(self):
        docs = list(examples(40))
        expected = [self.a.analyze(t) for t in docs]
        with ThreadPoolExecutor(4) as pool:
            self.assertEqual(list(pool.map(self.a.analyze, docs)), expected)

    def test_stream_arbitrary_byte_splits(self):
        text = "\n犬\r\n\nＡBＣ🙂\n終わり"
        data = text.encode()
        for mode in MODES:
            expected = self.a.batch(text.split("\n"), mode=mode)
            for i in range(len(data) + 1):
                chunks = [data[:i], "", data[i:]]
                self.assertEqual(list(self.a.stream(chunks, mode=mode)), expected)
            one_by_one = (data[i:i + 1] for i in range(len(data)))
            self.assertEqual(list(self.a.stream(one_by_one, mode=mode)), expected)
            self.assertEqual(list(self.a.stream([text, "\n"], mode=mode)), expected)
        self.assertEqual(list(self.a.stream([])), [])
        self.assertEqual(list(self.a.stream(["\n\n"])), [[], []])

    def test_invalid_inputs(self):
        for bad in [b"\xc0\x80", b"\xed\xa0\x80", b"\x80", b"a\xe3", b"\xf4\x90\x80\x80"]:
            for mode in MODES:
                with self.assertRaises(UnicodeError):
                    self.a.analyze(bad, mode=mode)
            with self.assertRaises(UnicodeError):
                self.a.batch(["ok", bad, ""], threads=2)
            with self.assertRaises(UnicodeError):
                list(self.a.stream([b"ok\n", bad]))
            self.assertEqual(self.a.wakati("犬"), ["犬"])
        with self.assertRaises(TypeError):
            self.a.analyze(123)
        with self.assertRaises(ValueError):
            self.a.analyze("猫", mode="other")
        for n in (0, -1, 257, 2.5):
            with self.assertRaises(ValueError):
                self.a.batch(["犬"], threads=n)

    def test_lifetime(self):
        with self.assertRaises(OSError):
            Analyzer(MODEL / "missing")
        with self.assertRaises(ValueError):
            Analyzer(str(MODEL) + "\0suffix")
        with Analyzer(MODEL) as other:
            saved = other.analyze("食べた")
            other.analyze("あ" * 100)
        other.close()
        self.assertEqual(saved, self.a.analyze("食べた"))
        with self.assertRaises(RuntimeError):
            other.analyze("猫")
        with self.assertRaises(RuntimeError):
            other.batch(["猫"])
        with self.assertRaises(RuntimeError):
            _ = other.cost


class TestScorer(unittest.TestCase):
    def test_boundaries_and_tags(self):
        text = "猫 犬の庭"
        gold = index_tokens(text, [dict(surface=w, pos="名詞", reading="*", lemma=w)
                                   for w in ["猫", "犬", "の", "庭"]])
        pred = index_tokens(text, [dict(surface=w, pos="名詞", reading="*", lemma=w, unknown=w == "庭")
                                   for w in ["猫", "犬の", "庭"]])
        rates = metrics(score(text, gold, pred, {"猫", "犬", "の"}, True), True)
        self.assertEqual(rates["boundary_precision"], 1)
        self.assertEqual(rates["boundary_recall"], .5)
        self.assertAlmostEqual(rates["boundary_f1"], 2 / 3)
        self.assertEqual(rates["pos_accuracy"], .5)
        self.assertEqual(rates["pos_given_span"], 1)
        self.assertEqual(rates["unknown_accuracy"], 1)
        self.assertEqual(rates["sentence_exact"], 0)
        self.assertIsNone(rates["reading_accuracy"])
        with self.assertRaises(ValueError):
            index_tokens(text, [dict(surface="猫"), dict(surface="庭")])


if __name__ == "__main__":
    unittest.main()
