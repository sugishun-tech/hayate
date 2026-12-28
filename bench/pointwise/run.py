#!/usr/bin/env python3
"""Offline KWDLC experiment. Run from the Hayate repository root."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shlex
import statistics
import struct
import subprocess

source = Path(__file__).resolve().parent / "experiment.c"
build = source.parents[2] / "build" / "pointwise"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("folder", type=Path, help="directory with train.JAG and test.JAG")
parser.add_argument("--rounds", type=int, choices=range(1, 100), default=9, metavar="N")
parser.add_argument("--loops", type=int, choices=range(1, 1001), default=24, metavar="N")
parser.add_argument("--cpu", type=int, default=None, help="logical CPU, default minimum available")
parser.add_argument("--sanitize", action="store_true")
a = parser.parse_args()
cpu = min(os.sched_getaffinity(0)) if a.cpu is None else a.cpu
os.sched_setaffinity(0, {cpu})
build.mkdir(parents=True, exist_ok=True)
compiler = shlex.split(os.getenv("CC", "cc"))
flags = ["-std=c17", "-Wall", "-Wextra", "-Wpedantic"]
if a.sanitize:
    flags.extend(["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                  "-fno-omit-frame-pointer", "-no-pie"])
else:
    flags.append("-O3")
binary = build / ("sanitized" if a.sanitize else "experiment")
subprocess.run([*compiler, *flags, str(source), "-o", str(binary)], check=True)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def pack(path):
    data = path.read_bytes()
    docs, chars, size, words = 0, 0, 0, 0
    block = bytearray(4)
    line, labels = bytearray(), bytearray()
    for row in data.decode("utf8").split("\n"):
        row = row.removesuffix("\r")
        if not row:
            continue
        if row == "EOS":
            if not line or not labels or len(labels) > 2048:
                raise ValueError(f"{path}: invalid sentence length")
            block.extend(struct.pack("<II", len(line), len(labels)))
            block.extend(line)
            block.extend(labels)
            docs += 1
            size += len(line)
            chars += len(labels)
            line.clear()
            labels.clear()
        else:
            surface, sep, _ = row.partition("\t")
            if not sep or not surface:
                raise ValueError(f"{path}: invalid row")
            line.extend(surface.encode("utf8"))
            labels.extend(bytes(len(surface) - 1))
            labels.append(1)
            words += 1
    if labels or not 0 < docs <= 200000 or chars > 1000000 or words == docs:
        raise ValueError(f"{path}: incomplete, oversized or no internal boundaries")
    struct.pack_into("<I", block, 0, docs)
    return block, dict(sha256=sha256(data), docs=docs, chars=chars, bytes=size, words=words)


train_data, train = pack(a.folder / "train.JAG")
test_data, test = pack(a.folder / "test.JAG")
if train["sha256"] == test["sha256"]:
    raise ValueError("train/test files must differ")
result = subprocess.check_output([str(binary), str(a.rounds), str(a.loops)],
                                 input=train_data + test_data).decode("ascii")
groups = {"0": {}, "1": {}, "2": {}}
for line in result.splitlines():
    phase, group, *cols = line.split()
    g = groups[group]
    if phase == "train":
        g.update(epochs=int(cols[0]), train_seconds=float(cols[1]), variants={})
    elif phase == "eval":
        mode, *numbers = cols
        nbytes, peak, entries, tp, pred, gold, correct, flipped = map(int, numbers)
        if gold != test["words"] - test["docs"]:
            raise ValueError("boundary count mismatch")
        g.update(max_abs_epoch_sum=peak, dictionary_entries=entries)
        g["variants"][mode] = dict(
            inference_table_bytes=nbytes, tp=tp, pred=pred, gold=gold,
            precision=tp / pred if pred else 0, recall=tp / gold,
            f1=2 * tp / (pred + gold), sentence_matches=correct,
            sentence_accuracy=correct / test["docs"], differences_from_i32=flipped,
            seconds=[])
    elif phase == "time":
        mode, elapsed, checksum = cols
        variant = g["variants"][mode]
        if (variant["pred"] + test["docs"]) * a.loops != int(checksum):
            raise ValueError("output checksum changed")
        variant["seconds"].append(float(elapsed))
    else:
        raise ValueError("unexpected output")
for g in groups.values():
    for r in g["variants"].values():
        if len(r["seconds"]) != a.rounds:
            raise ValueError("trial count mismatch")
        rates = [test["bytes"] * a.loops / sec / 1e6 for sec in r["seconds"]]
        median = statistics.median(rates)
        r.update(median_MB_s=median, min_MB_s=min(rates), max_MB_s=max(rates),
                 mad_MB_s=statistics.median(abs(rate - median) for rate in rates),
                 median_chars_s=median * 1e6 * test["chars"] / test["bytes"])
cpu_model = next((line.partition(":")[2].strip() for line in Path("/proc/cpuinfo").read_text().splitlines()
                  if line.startswith("model name")), None)
report = dict(
    experiment="KWDLC interior boundary detection; UTF-8 to dense flags, one thread",
    machine=platform.machine(), cpu_model=cpu_model, cpu=cpu,
    compiler=subprocess.check_output([*compiler, "--version"], text=True).splitlines()[0],
    flags=flags, source_sha256=sha256(source.read_bytes()), train=train, test=test,
    warmups=1, rounds=a.rounds, loops=a.loops,
    bytes_per_trial=test["bytes"] * a.loops,
    no_lexicon=groups["0"], train_lexicon=groups["1"], leave_sentence_out=groups["2"])
print(json.dumps(report, indent=2, ensure_ascii=False))
