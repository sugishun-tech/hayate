"""Mixed-script, indexing and glossary contracts of the practical mode."""
from pathlib import Path
import subprocess as sp
import tempfile
import unittest
import unicodedata
from unittest.mock import patch

import hayate
from test_learned import line, run

MODE = "practical"


class Practical(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.a = hayate.Analyzer(mode=MODE)

    @classmethod
    def tearDownClass(cls):
        cls.a.close()

    def test_boundaries(self):
        for target in (
            "Ｃ＋＋ と C# で Node.js を 使う 。",
            "時給 1,500 円 、 年収 ３５０万 円 。",
            "1億2,500万 円 と 4千万 円",
            "９：００ ～ １８：００ 、 12:15:40",
            "20 kg と 2.5 cm 、 3D と 5G 、 5 g",
            "計算 1 + 2 = 3 、 A / B 。",
            "開発 👩🏽‍💻 🇯🇵 ❤️ と 音楽 🎼",
            "求人 は https://example.jp/a?q=SQL&x=1 。",
            "連絡 は jobs+web@example.co.jp へ 。",
            "https://example.com/a(1) （ 詳細 ）",
            "#求人 を 探す 。",
        ):
            with self.subTest(target=target):
                self.assertEqual(self.a.wakati(target.replace(" ", "")), target.split())
        words = ("2026-12-29 2026/12/1 2026-12-29T09:05:00+09:00 "
                 "C++17 F# .NET GPT-4o v1.2.3 ＰｙＴｈｏｎ３ @hayate_dev x_y").split()
        self.assertEqual(self.a.wakati("　".join(words)), words)

    def test_attributes_keys_and_offsets(self):
        text = "ｱﾙﾊﾞｲﾄ　アルハ\u3099イト か\u3099　ＰｙＴｈｏｎ３ Ｃ＋＋ ｳﾞｪｸﾞｶﾞ 働いた"
        rows = self.a.analyze(text)
        self.assertEqual([r["surface"] for r in rows], text.split())
        self.assertEqual([r["key"] for r in rows],
                         ["アルバイト", "アルバイト", "が", "python3", "c++", "ヴェグガ", "働いた"])
        for r in rows:
            self.assertEqual(text.encode()[r["start"]:r["end"]].decode(), r["surface"])
        for r in rows[:2]:
            self.assertFalse(r["unknown"])
            self.assertEqual((r["pos"], r["lemma"], r["reading"]), ("名詞", "アルバイト", "あるばいと"))
        self.assertEqual(rows[-2]["reading"], "ゔぇぐが")
        self.assertEqual(rows[-1]["lemma"], "働く")
        self.assertEqual(self.a.cost, 0)
        self.assertEqual(run(MODE, text.encode()), line(rows).encode())
        for narrow in ("ｶﾌｪｽﾀｯﾌの求人", "ﾃﾞｰﾀｽﾄｱの求人"):
            wide = unicodedata.normalize("NFKC", narrow)
            self.assertEqual([r["key"] for r in self.a.analyze(narrow)], self.a.wakati(wide))

    def test_normalization_table(self):
        # Compare the supported kana subset with the Unicode implementation.
        for i in range(0xff61, 0xffa0):
            for mark in ("", "ﾞ", "ﾟ"):
                s = chr(i) + mark
                expected = unicodedata.normalize("NFKC", s)
                self.assertEqual("".join(t["key"] for t in self.a.analyze(s)), expected)
        for s in ("\0", "A\0Ｂ", "𠮷\U000e0100", "，", "ﬀ", "①"):
            rows = self.a.analyze(s)
            self.assertEqual("".join(r["surface"] for r in rows), s)
            self.assertEqual("".join(r["key"] for r in rows), {"A\0Ｂ":"a\0b", "，":","}.get(s, s))

    def test_default_override_and_stream(self):
        texts = ["東京のＣ＋＋求人", "", "ﾊﾟｰﾄで働いた。", "👩‍💻x\0y", "ＡＢＣ" * 400]
        raw = ("\n".join(texts)).encode()
        expected = [self.a.analyze(t, MODE) for t in texts]
        self.assertEqual(self.a.batch(texts, threads=3), expected)
        self.assertEqual(list(self.a.stream(raw[i:i+1] for i in range(len(raw)))), expected)
        self.assertEqual(run(MODE, raw), "".join(map(line, expected)).encode())
        self.assertNotIn("key", self.a.analyze("求人", mode="refine")[0])
        self.assertIn("key", self.a.analyze("求人")[0])
        with self.assertRaises(ValueError):
            hayate.Analyzer(mode="other")

    def test_user_dictionary(self):
        with tempfile.TemporaryDirectory() as folder:
            source, user = (Path(folder)/f for f in ("words.tsv", "user.hyd"))
            source.write_text(
                "求人検索\t求人検索\t名詞\tきゅうじんけんさく\t*\t*\t-300\n"
                "求人検索エンジン\t求人検索エンジン\t名詞\t誤\t*\t*\t90\n"
                "求人検索エンジン\t検索器\t名詞\tきゅうじんけんさくえんじん\t*\t*\t10\n"
                "Python\t蛇\t名詞\tへび\t*\t*\t0\n"
                "アルバイト\tバイト\t名詞\tばいと\t*\t*\t0\n", encoding="utf8")
            sp.run(["tools/hayate-dict", "-o", user, source], check=True, capture_output=True)
            with hayate.Analyzer(mode=MODE, user_dictionary=user) as a:
                text = "求人検索エンジンでｱﾙﾊﾞｲﾄ Python3.12 https://host/Python"
                rows = a.analyze(text)
                self.assertEqual([r["surface"] for r in rows],
                                 ["求人検索エンジン", "で", "ｱﾙﾊﾞｲﾄ", "Python3.12", "https://host/Python"])
                self.assertEqual((rows[0]["lemma"], rows[0]["reading"], rows[0]["unknown"]),
                                 ("検索器", "きゅうじんけんさくえんじん", False))
                self.assertEqual(rows[2]["lemma"], "バイト")
                self.assertEqual(run(MODE, text.encode(), "-u", str(user)), line(rows).encode())
                self.assertEqual(run(MODE, text.encode(), "-u", str(user), "-w"),
                                 (" ".join(a.wakati(text))+"\n").encode())
                user.unlink()
                self.assertEqual(a.batch([text] * 12, threads=4), [rows] * 12)
                self.assertEqual(a.wakati("求人検索エンジン" * 150), ["求人検索エンジン"] * 150)
                self.assertEqual(a.analyze(text, "refine"), self.a.analyze(text, "refine"))
                self.assertEqual(a.analyze(text, "full"), self.a.analyze(text, "full"))
            with self.assertRaises(OSError):
                hayate.Analyzer(user_dictionary=user)
        with self.assertRaises(ValueError):
            hayate.Analyzer(user_dictionary="build/hayate.hyd")
        with self.assertRaises(ValueError):
            hayate.Analyzer(user_dictionary="bad\0name")

    def test_model_requirements(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root/"refine.bin").symlink_to(Path("models/refine.bin").resolve())
            with hayate.Analyzer(models=root) as a:
                self.assertEqual(a.wakati("猫", "refine"), ["猫"])
                with self.assertRaises(ValueError):
                    a.wakati("猫", MODE)
                with self.assertRaises(ValueError):
                    hayate.Analyzer(mode=MODE, models=root)
                (root/"tags.bin").symlink_to(Path("models/tags.bin").resolve())
                self.assertEqual(a.wakati("猫", MODE), ["猫"])
            with hayate.Analyzer(mode=MODE, models=root) as a, patch.object(
                    hayate, "_open_learned", side_effect=AssertionError):
                self.assertIs(a._engines[MODE], a._engines["refine"])
                self.assertEqual(a.wakati("Ｃ＋＋"), ["Ｃ＋＋"])
                self.assertEqual(a.analyze("会社")[0]["pos"], "名詞")


if __name__ == "__main__":
    unittest.main()
