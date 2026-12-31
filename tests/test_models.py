"""Exercise the bundled pairs through both the named and file-based APIs."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from hayate import Analyzer

MODELS = ("juman", "ipadic", "unidic")
TEXTS = ["東京で働いた。", "その会社の従業員は食べました。", "東京都立大学で研究する。",
         "Ｃ＋＋とJavaの開発者", "介護福祉士の求人です。", "2026-12-31 13:00", "𠮷野家とﾊﾟﾝ", ""]
DATA = "".join(s + "\n" for s in TEXTS).encode()


def command(*args, check=True):
    return subprocess.run(["build/hayate", *args], input=DATA, check=check, capture_output=True)


def tsv(docs):
    def line(r):
        values = [r[k] for k in ("surface", "lemma", "pos", "reading", "ctype", "cform")]
        return "\t".join(values + [str(int(r["unknown"]))]) + "\n"
    return "".join("".join(map(line, rows)) + "EOS\n" for rows in docs).encode()


class Models(unittest.TestCase):
    def test_bundled(self):
        # Keep all three live and interleave their work. Integer token IDs
        # are local to one model and must never index another tag cache.
        with ExitStack() as stack:
            opened = {name: stack.enter_context(Analyzer(model=name)) for name in MODELS}
            with ThreadPoolExecutor(3) as jobs:
                pending = {name: jobs.submit(a.batch, TEXTS, threads=2) for name, a in opened.items()}
            outputs = []
            for name, a in opened.items():
                with self.subTest(model=name):
                    docs = pending[name].result()
                    self.assertEqual(docs, list(a.stream([DATA[:2], DATA[2:]])))
                    self.assertEqual(docs, [a.analyze(s) for s in TEXTS])
                    parts = [[row["surface"] for row in doc] for doc in docs]
                    self.assertEqual(parts, [a.wakati(s) for s in TEXTS])
                    self.assertEqual(["".join(words) for words in parts], [s.replace(" ", "") for s in TEXTS])
                    expected = tsv(docs)
                    outputs.append(expected)
                    self.assertEqual(command("--model", name).stdout, expected)
                    self.assertEqual(command("--model=" + name, "-w").stdout,
                                     "".join(" ".join(words) + "\n" for words in parts).encode())
                    # Existing custom model directories still work, including short-unit metadata.
                    directory = Path("models") if name == "juman" else Path("models", name)
                    self.assertEqual(command("-M", directory).stdout, expected)
                    with Analyzer(models=directory) as manual:
                        self.assertEqual(manual.batch(TEXTS), docs)
            self.assertEqual(command().stdout, outputs[0])
            self.assertEqual(len(set(outputs)), len(MODELS))

    def test_segmentation(self):
        for name in MODELS:
            with self.subTest(model=name), Analyzer(model=name) as a:
                verb = ["働いた"] if name == "juman" else ["働い", "た"]
                self.assertEqual(a.wakati("東京で働いた。"), ["東京", "で", *verb, "。"])
                tech = ["C", "+", "+"] if name == "unidic" else ["C++"]
                self.assertEqual(a.wakati("C++"), tech)

    def test_custom_root(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "ipadic").symlink_to(Path("models/ipadic").resolve(), target_is_directory=True)
            expected = command("--model", "ipadic").stdout
            with patch.dict(os.environ, HAYATE_MODELS=tmp):
                self.assertEqual(command("--model", "ipadic").stdout, expected)
                with Analyzer(model="ipadic") as a:
                    self.assertEqual(tsv(a.batch(TEXTS)), expected)
                for name in ("juman", "unidic"):
                    with self.assertRaises(ValueError):
                        Analyzer(model=name)
                    self.assertNotEqual(command("--model", name, check=False).returncode, 0)
            for filename in ("tags.bin", "refine.bin"):
                (root / filename).symlink_to(Path("models", filename).resolve())
            # Never silently fall back to the default pair.
            self.assertNotEqual(command("--model", "unidic", "-M", root, check=False).returncode, 0)
            with self.assertRaises(ValueError):
                Analyzer(model="unidic", models=root)

    def test_invalid(self):
        for name in ("", "UD", "unknown", "../unidic", "ipadic/", None, 1, "unidic\0"):
            with self.assertRaises(ValueError):
                Analyzer(model=name)
        for args in ([], [""], ["../unidic"], ["unknown"], ["ipadic", "--model", "juman"]):
            p = command("--model", *args, check=False)
            self.assertEqual((p.returncode, p.stdout), (2, b""))

    def test_user_dictionary(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp, "user.hyd")
            subprocess.run(["tools/hayate-dict", "-o", path, "examples/user.tsv"], check=True,
                           capture_output=True)
            for name in MODELS:
                with Analyzer(model=name, user_dictionary=path) as a:
                    self.assertEqual(a.wakati("求人検索エンジン"), ["求人検索エンジン"])
                    self.assertEqual(a.analyze("求人検索エンジン")[0]["reading"], "キュウジンケンサクエンジン")
                    self.assertEqual(command("--model", name, "-u", path).stdout, tsv(a.batch(TEXTS)))


if __name__ == "__main__":
    unittest.main()
