"""Regression tests for Analyzer ownership, native output and metadata reuse."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import hayate


ROOT = Path(__file__).resolve().parents[1]
MODES = ("swift", "refine", "balanced")


def install(directory, names):
    for name in names:
        filename = name + ".bin"
        (directory / filename).symlink_to(ROOT / "models" / filename)


class Preload(unittest.TestCase):
    def test_shared_handles_before_first_call(self):
        with TemporaryDirectory() as folder, \
                patch.object(hayate, "_open_learned", wraps=hayate._open_learned) as load, \
                patch.object(hayate, "_prefault", wraps=hayate._prefault) as touch, \
                patch.object(hayate, "_new", wraps=hayate._new) as new, \
                patch.object(hayate, "_close", wraps=hayate._close) as close:
            directory = Path(folder)
            install(directory, (*MODES, "tags"))
            with hayate.Analyzer(models=directory) as analyzer:
                self.assertEqual((load.call_count, touch.call_count, new.call_count), (1, 2, 2))
                for path in directory.iterdir():
                    path.unlink()
                for mode in (*MODES, "practical"):
                    words = analyzer.wakati("猫が走った。", mode)
                    rows = analyzer.analyze("猫が走った。", mode)
                    self.assertEqual(words, [r["surface"] for r in rows])
                    self.assertEqual(analyzer.batch(["猫が走った。"], mode), [rows])
                self.assertEqual((load.call_count, touch.call_count, new.call_count), (1, 2, 2))
            analyzer.close()
            self.assertEqual(close.call_count, 2)
            with self.assertRaises(RuntimeError):
                analyzer.wakati("猫")

    def test_common_features_ready_on_first_call(self):
        with hayate.Analyzer() as analyzer, patch.object(
                hayate, "_get_many", side_effect=AssertionError):
            self.assertEqual(analyzer.analyze("。", "balanced")[0]["surface"], "。")
            self.assertTrue(analyzer.analyze("QzZqQ")[0]["unknown"])

    def test_partial_and_corrupt_installations(self):
        with TemporaryDirectory() as folder:
            directory = Path(folder)
            install(directory, ("balanced",))
            with hayate.Analyzer(models=directory) as analyzer:
                (directory / "balanced.bin").unlink()
                self.assertEqual(analyzer.wakati("猫", "balanced"), ["猫"])
                with self.assertRaises(ValueError):
                    analyzer.analyze("猫", "balanced")
                self.assertEqual(analyzer.wakati("猫"), ["猫"])
            (directory / "balanced.bin").write_bytes(b"bad")
            with patch.object(hayate, "_close", wraps=hayate._close) as close:
                with self.assertRaises(ValueError):
                    hayate.Analyzer(models=directory)
                self.assertEqual(close.call_count, 1)  # Release the open dictionary.

    def test_native_wakati_and_cost(self):
        text = "猫\0犬\x1cA\x85B\u3000𠮷野家 ＡＢＣ " + "求人募集。" * 500
        with hayate.Analyzer() as analyzer:
            for mode in ("full", "search", *MODES, "practical"):
                rows = analyzer.analyze(text, mode)
                expected = [t["surface"] for t in rows]
                cost = analyzer.cost
                analyzer.analyze("別の入力")
                with patch.object(analyzer, "analyze", side_effect=AssertionError):
                    self.assertEqual(analyzer.wakati(text.encode(), mode), expected)
                    self.assertEqual(analyzer.cost, cost)
                    self.assertEqual(analyzer.wakati("", mode), [])
                    with self.assertRaises(UnicodeError):
                        analyzer.wakati(b"\xff", mode)

    def test_metadata_blocks_and_cache_collisions(self):
        text = "猫 犬 鳥 " * 300
        with hayate.Analyzer() as analyzer:
            expected = analyzer.analyze(text, "balanced")
        # Force different IDs into the same slot, including across block edges.
        with patch.object(hayate, "_cache_size", 1), hayate.Analyzer() as analyzer, \
                patch.object(hayate, "_get_many", wraps=hayate._get_many) as get:
            rows = analyzer.analyze(text, "balanced")
            self.assertEqual(rows, expected)
            self.assertGreater(get.call_count, 1)
            self.assertLessEqual(get.call_count, (len(rows) + 255) // 256)
            rows[0]["lemma"] = "changed by caller"
            self.assertEqual(analyzer.batch([text, text], "balanced", 2), [expected, expected])

    def test_shared_scratch(self):
        jobs = [(text, mode) for text in ("ヴェグガ", "カナ\0猫", "ＡBｃ", "東京" * 1050)
                for mode in ("search", "full", "balanced", "swift", "practical")]
        with hayate.Analyzer() as analyzer:
            def run(args):
                text, mode = args
                return analyzer.wakati(text, mode), analyzer.analyze(text, mode)

            expected = [run(job) for job in jobs]
            with ThreadPoolExecutor(4) as pool:
                self.assertEqual(list(pool.map(run, jobs * 3)), expected * 3)


if __name__ == "__main__":
    unittest.main()
