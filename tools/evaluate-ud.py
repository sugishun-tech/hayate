#!/usr/bin/env python3
"""Evaluate the three installed segmenters on the held-out Japanese GSD test split."""
import argparse
from collections import Counter, defaultdict
from hashlib import sha256
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
TEST = "5f50ee6ed45c7ebda3787e593eaf5e9a225f25e53f6b4b32df778031862c843f"


def sentences(path):
    if sha256(path.read_bytes()).hexdigest() != TEST:
        raise ValueError("Expected UD_Japanese-GSD r2.19 ja_gsd-ud-test.conllu")
    words = []
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            if line.startswith("#"):
                continue
            if not line.strip():
                if words:
                    yield words
                    words = []
            else:
                idx, form, _ = line.split("\t", 2)
                if idx.isdecimal():
                    if not form or any(c.isspace() for c in form):
                        raise ValueError("unexpected empty or whitespace-bearing FORM")
                    words.append(form)
    if words:
        yield words


def positions(words):
    start = 0
    spans = set()
    for w in words:
        end = start + len(w)
        spans.add((start, end))
        start = end
    cuts = {b for _, b in spans if b != start}
    return spans, cuts


def evaluate(name, gold):
    texts = ["".join(words) for words in gold]
    result = subprocess.run([ROOT / "build/hayate", "-M", ROOT / "models", "--model", name, "-w"],
                            input="".join(s + "\n" for s in texts).encode(), stdout=subprocess.PIPE, check=True)
    lines = result.stdout.decode().splitlines()
    if len(lines) != len(texts):
        raise ValueError("sentence count mismatch")
    counts = Counter()
    repeated = defaultdict(list)
    for sentence, ref, line in zip(texts, gold, lines):
        actual = line.split(" ")
        if "".join(actual) != sentence:
            raise ValueError("surface mismatch")
        counts["exact"] += actual == ref
        correct, cuts = positions(ref)
        guessed, boundaries = positions(actual)
        for metric, target, output in [("token", correct, guessed), ("boundary", cuts, boundaries)]:
            counts[metric, "gold"] += len(target)
            counts[metric, "predicted"] += len(output)
            counts[metric, "correct"] += len(output & target)
        for start, end in correct:
            if end - start >= 2:
                repeated[sentence[start:end]].append((start, end) in guessed)
    print(name)
    for metric in ("token", "boundary"):
        tp = counts[metric, "correct"]
        total = counts[metric, "gold"]
        pred = counts[metric, "predicted"]
        print(f"  {metric}: TP={tp}, predicted={pred}, gold={total}, F1={2*tp/(total+pred):.4%}")
    print(f"  exact: {counts['exact']}/{len(gold)}")
    # A consistency diagnostic anchored to repeated gold words, not a UD metric.
    groups = [hits for hits in repeated.values() if len(hits) >= 2]
    print(f"  repeated types correct in every occurrence: {sum(map(all, groups))}/{len(groups)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("test", type=Path)
    docs = list(sentences(parser.parse_args().test))
    for model in ("juman", "ipadic", "unidic"):
        evaluate(model, docs)
