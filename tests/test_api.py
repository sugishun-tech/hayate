"""Run with PYTHONPATH=python python3 tests/test_api.py after make."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from random import Random
import unicodedata
import unittest

from accuracy import dataset, index_tokens, metrics, score
from hayate import Analyzer

HERE = Path(__file__).resolve().parent
MODELS = HERE.parent / "models"
SPACES = (" \t\n\v\f\r\x85\xa0\u1680" + "".join(map(chr, range(0x2000, 0x200b))) +
          "\u2028\u2029\u202f\u205f\u3000")
FIELDS = {"start", "end", "surface", "pos", "lemma", "reading", "ctype", "cform", "unknown", "key"}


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
        elif "｡" <= ch <= "ﾟ":
            ch = unicodedata.normalize("NFKC", ch)
        out.append(ch.lower() if "A" <= ch <= "Z" else ch)
    return unicodedata.normalize("NFC", "".join(out))


class TestAnalyzer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.a = Analyzer()

    @classmethod
    def tearDownClass(cls):
        cls.a.close()

    def test_repeated_kana(self):
        text = "すもももももももものうち"
        parts = ["すもも", "も", "もも", "も", "もも", "の", "うち"]
        self.assertEqual(self.a.wakati(text), parts)
        rows = self.a.analyze(text)
        self.assertEqual([r["pos"] for r in rows], ["名詞", "助詞"] * 3 + ["名詞"])
        for key in ("surface", "lemma", "reading"):
            self.assertEqual([r[key] for r in rows], parts)
        self.assertFalse(any(r["unknown"] for r in rows))

    def test_repetition_context(self):
        for text, expected in (
            ("すももも桃も桃のうち。", "すもも も 桃 も 桃 の うち 。"),
            ("桃もももももものうち", "桃 も もも も もも の うち"),
            ("みかんもももも好き", "みかん も もも も 好き"),
            ("「リンゴもももも好き」", "「 リンゴ も もも も 好き 」"),
        ):
            with self.subTest(text=text):
                self.assertEqual(self.a.wakati(text), expected.split())
                rows = self.a.analyze(text)
                self.assertEqual([r["surface"] for r in rows], expected.split())
                for row in rows:
                    if row["surface"] in ("も", "もも"):
                        self.assertEqual(row["pos"], "助詞" if row["surface"] == "も" else "名詞")

    def test_decoder_equivalence(self):
        # A trailing ASCII space forces the general UTF-8 decoder, with
        # identical original token spans and no change to the input run.
        for text in ("東京で働いた。", "すもももももももものうち", "ｱﾙﾊﾞｲﾄ",
                     "ハ\u309aンとカ\u3099ム", "全角Ｃ＋＋", "葛\ufe00の花",
                     "１，５００円", "ハ\u309a" * 257, "お茶。" * 171):
            with self.subTest(text=text[:40]):
                self.assertEqual(len(text.encode()), 3 * len(text))
                self.assertEqual(self.a.analyze(text), self.a.analyze(text + " "))
                self.assertEqual(self.a.wakati(text), self.a.wakati(text + " "))

    def test_standard(self):
        first = self.a.analyze("食べました。")[0]
        self.assertEqual(first, dict(start=0, end=6, surface="食べ", lemma="食べる",
                                    pos="動詞", reading="たべ", ctype="母音動詞",
                                    cform="基本連用形", unknown=False, key="食べ"))
        self.assertTrue(self.a.analyze("Kewryomuna")[0]["unknown"])

    def test_reject_legacy_arguments(self):
        with self.assertRaises(TypeError):
            Analyzer(mode="practical")
        with self.assertRaises(TypeError):
            Analyzer(dictionary="missing.hyd")
        for fn, arg in ((self.a.analyze, "猫"), (self.a.wakati, "猫"),
                        (self.a.batch, ["猫"]), (self.a.stream, ["猫"])):
            with self.assertRaises(TypeError):
                fn(arg, mode="practical")
            with self.assertRaises(TypeError):
                fn(arg, "practical")

    def test_whitespace(self):
        for space in SPACES:
            with self.subTest(code=hex(ord(space))):
                text = "猫" + space + "犬"
                rows = self.a.analyze(text)
                self.assertEqual([r["surface"] for r in rows], ["猫", "犬"])
                self.assertEqual(rows[1]["start"], len(("猫" + space).encode()))
                self.assertEqual(self.a.wakati(text), ["猫", "犬"])

    def test_search(self):
        rows = self.a.analyze("ｐＹＴＨＯＮ３ C++ １２３")
        self.assertEqual([t["key"] for t in rows], ["python3", "c++", "123"])
        self.assertEqual(rows[0]["surface"], "ｐＹＴＨＯＮ３")
        rows = self.a.analyze("C#、Java C++。開発")
        self.assertEqual([t["key"] for t in rows], ["c#", "、", "java", "c++", "。", "開発"])
        rows = self.a.analyze("Ｃ＃ Ｃ＋＋ ＰＹ＿３")
        self.assertEqual([t["key"] for t in rows], ["c#", "c++", "py_3"])

    def test_gold_documents(self):
        for filename in ["gold.tsv", "gold_holdout.tsv"]:
            for _, text, _ in dataset(HERE / filename):
                with self.subTest(text=text):
                    rows = self.a.analyze(text)
                    self.assertEqual(self.a.wakati(text), [t["surface"] for t in rows])
                    index_tokens(text, rows)

    def test_roundtrip_property(self):
        for text in ["", SPACES, "A\0B", "a" * 4097, "も" * 1023, *examples(500)]:
            raw = text.encode()
            with self.subTest(text=text[:64]):
                rows = self.a.analyze(raw)
                self.assertEqual(rows, self.a.analyze(text))
                end = 0
                pieces = []
                for token in rows:
                    lo, hi = token["start"], token["end"]
                    self.assertTrue(end <= lo < hi <= len(raw))
                    self.assertTrue(all(c in SPACES for c in raw[end:lo].decode()))
                    word = raw[lo:hi].decode()
                    pieces.append(word)
                    self.assertEqual(token["surface"], word)
                    self.assertIs(type(token["unknown"]), bool)
                    self.assertEqual(set(token), FIELDS)
                    self.assertEqual(token["key"], search_key(word))
                    end = hi
                self.assertEqual("".join(pieces), "".join(c for c in text if c not in SPACES))
                self.assertEqual(self.a.wakati(raw), pieces)

    def test_batch_order(self):
        docs = ["", "猫", b"x\0y", *examples(24)]
        self.assertEqual(self.a.batch([]), [])
        expected = [self.a.analyze(t) for t in docs]
        for threads in (1, 2, 4):
            self.assertEqual(self.a.batch(iter(docs), threads=threads), expected)
        self.assertEqual(self.a.batch(["犬"], threads=8), [self.a.analyze("犬")])

    def test_shared_analyzer(self):
        docs = list(examples(40))
        expected = [self.a.analyze(t) for t in docs]
        with ThreadPoolExecutor(4) as pool:
            self.assertEqual(list(pool.map(self.a.analyze, docs)), expected)

    def test_stream_arbitrary_byte_splits(self):
        text = "\n犬\r\n\nＡBＣ🙂\n終わり"
        data = text.encode()
        expected = self.a.batch(text.split("\n"))
        for i in range(len(data) + 1):
            chunks = [data[:i], "", data[i:]]
            self.assertEqual(list(self.a.stream(chunks)), expected)
        one_by_one = (data[i:i + 1] for i in range(len(data)))
        self.assertEqual(list(self.a.stream(one_by_one)), expected)
        self.assertEqual(list(self.a.stream([text, "\n"])), expected)
        self.assertEqual(list(self.a.stream([])), [])
        self.assertEqual(list(self.a.stream(["\n\n"])), [[], []])

    def test_invalid_inputs(self):
        for bad in [b"\xc0\x80", b"\xed\xa0\x80", b"\x80", b"a\xe3", b"\xf4\x90\x80\x80"]:
            with self.assertRaises(UnicodeError):
                self.a.analyze(bad)
            with self.assertRaises(UnicodeError):
                self.a.wakati(bad)
            with self.assertRaises(UnicodeError):
                self.a.batch(["ok", bad, ""], threads=2)
            with self.assertRaises(UnicodeError):
                list(self.a.stream([b"ok\n", bad]))
            self.assertEqual(self.a.wakati("犬"), ["犬"])
        with self.assertRaises(TypeError):
            self.a.analyze(123)
        for n in (0, -1, 257, 2.5):
            with self.assertRaises(ValueError):
                self.a.batch(["犬"], threads=n)

    def test_lifetime(self):
        with self.assertRaises(ValueError):
            Analyzer(models=MODELS / "missing")
        with self.assertRaises(ValueError):
            Analyzer(models=str(MODELS) + "\0suffix")
        with Analyzer(models=MODELS) as other:
            saved = other.analyze("食べた")
            other.analyze("あ" * 100)
        other.close()
        self.assertEqual(saved, self.a.analyze("食べた"))
        with self.assertRaises(RuntimeError):
            other.analyze("猫")
        with self.assertRaises(RuntimeError):
            other.batch(["猫"])
        with self.assertRaises(RuntimeError):
            other.wakati("猫")


class TestScorer(unittest.TestCase):
    def test_boundaries_and_tags(self):
        text = "猫 犬の庭"
        gold = index_tokens(text, [dict(surface=w, pos="名詞", reading="*", lemma=w)
                                   for w in ["猫", "犬", "の", "庭"]])
        pred = index_tokens(text, [dict(surface=w, pos="名詞", reading="*", lemma=w)
                                   for w in ["猫", "犬の", "庭"]])
        rates = metrics(score(text, gold, pred))
        self.assertEqual(rates["boundary_precision"], 1)
        self.assertEqual(rates["boundary_recall"], .5)
        self.assertAlmostEqual(rates["boundary_f1"], 2 / 3)
        self.assertEqual(rates["pos_accuracy"], .5)
        self.assertEqual(rates["pos_given_span"], 1)
        self.assertAlmostEqual(rates["word_f1"], 4 / 7)
        self.assertEqual(rates["sentence_exact"], 0)
        self.assertIsNone(rates["reading_accuracy"])
        with self.assertRaises(ValueError):
            index_tokens(text, [dict(surface="猫"), dict(surface="庭")])

    def test_reading_comparison(self):
        def word(reading):
            return index_tokens("桃", [dict(surface="桃", pos="名詞", reading=reading, lemma="桃")])
        for actual, expected in (("もも", 1), ("も", 0), ("*", 0)):
            rates = metrics(score("桃", word("モモ"), word(actual)))
            self.assertEqual(rates["word_f1"], 1)
            self.assertEqual(rates["reading_accuracy"], expected)
            self.assertEqual(rates["sentence_exact"], expected)


if __name__ == "__main__":
    unittest.main()
