"""Regression tests for Analyzer ownership, native output and metadata reuse."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import hayate


ROOT = Path(__file__).resolve().parents[1]


class Preload(unittest.TestCase):
    def test_shared_handles_before_first_call(self):
        with TemporaryDirectory() as folder, \
                patch.object(hayate, "_open", wraps=hayate._open) as load, \
                patch.object(hayate, "_prefault", wraps=hayate._prefault) as touch, \
                patch.object(hayate, "_new", wraps=hayate._new) as new, \
                patch.object(hayate, "_close", wraps=hayate._close) as close:
            directory = Path(folder)
            for filename in ("refine.bin", "tags.bin"):
                (directory / filename).symlink_to(ROOT / "models" / filename)
            with hayate.Analyzer(models=directory) as analyzer:
                self.assertEqual((load.call_count, touch.call_count, new.call_count), (1, 1, 1))
                for path in directory.iterdir():
                    path.unlink()
                words = analyzer.wakati("猫が走った。")
                rows = analyzer.analyze("猫が走った。")
                self.assertEqual(words, [r["surface"] for r in rows])
                self.assertEqual(analyzer.batch(["猫が走った。"]), [rows])
                self.assertEqual((load.call_count, touch.call_count, new.call_count), (1, 1, 1))
            analyzer.close()
            self.assertEqual(close.call_count, 1)
            with self.assertRaises(RuntimeError):
                analyzer.wakati("猫")

    def test_common_features_ready_on_first_call(self):
        with hayate.Analyzer() as analyzer, patch.object(
                hayate, "_get_many", side_effect=AssertionError):
            self.assertEqual(analyzer.analyze("。")[0]["surface"], "。")
            self.assertTrue(analyzer.analyze("QzZqQ")[0]["unknown"])

    def test_initialization_cleanup(self):
        with patch.object(hayate, "_new", return_value=None), \
                patch.object(hayate, "_close", wraps=hayate._close) as close:
            with self.assertRaises(MemoryError):
                hayate.Analyzer()
            self.assertEqual(close.call_count, 1)
        with patch.object(hayate, "_get_range", side_effect=MemoryError), \
                patch.object(hayate, "_free", wraps=hayate._free) as release, \
                patch.object(hayate, "_close", wraps=hayate._close) as close:
            with self.assertRaises(MemoryError):
                hayate.Analyzer()
            self.assertEqual((release.call_count, close.call_count), (1, 1))

    def test_native_wakati(self):
        text = "猫\0犬\x1cA\x85B\u3000𠮷野家 ＡＢＣ " + "求人募集。" * 500
        with hayate.Analyzer() as analyzer:
            expected = [t["surface"] for t in analyzer.analyze(text)]
            analyzer.analyze("別の入力")
            with patch.object(analyzer, "analyze", side_effect=AssertionError):
                self.assertEqual(analyzer.wakati(text.encode()), expected)
                self.assertEqual(analyzer.wakati(""), [])
                with self.assertRaises(UnicodeError):
                    analyzer.wakati(b"\xff")

    def test_metadata_blocks_and_cache_collisions(self):
        text = "猫 犬 鳥 " * 300
        with hayate.Analyzer() as analyzer:
            expected = analyzer.analyze(text)
        # Force different IDs into the same slot, including across block edges.
        with patch.object(hayate, "_cache_size", 1), hayate.Analyzer() as analyzer, \
                patch.object(hayate, "_get_many", wraps=hayate._get_many) as get:
            rows = analyzer.analyze(text)
            self.assertEqual(rows, expected)
            self.assertGreater(get.call_count, 1)
            self.assertLessEqual(get.call_count, (len(rows) + 255) // 256)
            rows[0]["lemma"] = "changed by caller"
            self.assertEqual(analyzer.batch([text, text], threads=2), [expected, expected])

    def test_shared_scratch(self):
        jobs = ["ヴェグガ", "カナ\0猫", "ＡBｃ", "東京" * 1050]
        with hayate.Analyzer() as analyzer:
            def run(text):
                return analyzer.wakati(text), analyzer.analyze(text)

            expected = [run(job) for job in jobs]
            with ThreadPoolExecutor(4) as pool:
                self.assertEqual(list(pool.map(run, jobs * 3)), expected * 3)


if __name__ == "__main__":
    unittest.main()
