"""Time construction, first use and reuse separately, one Python call per line.

Run: PYTHONPATH=python python3 bench/preload.py --mode balanced
To measure another build, point PYTHONPATH and HAYATE_LIB at that build.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
from statistics import median
from time import perf_counter_ns

from hayate import Analyzer


def measure(method, docs, mode, repeat):
    start = perf_counter_ns()
    analyzer = Analyzer()
    ready = perf_counter_ns()
    try:
        run = getattr(analyzer, method)
        first = run(docs[0], mode)
        finish = perf_counter_ns()
        # One complete warm-up pass, with checks outside the timed sections.
        results = [run(doc, mode) for doc in docs]
        if first != results[0]:
            raise RuntimeError("first call differs from repeated call")
        start_run = perf_counter_ns()
        for _ in range(repeat):
            for doc in docs:
                run(doc, mode)
        elapsed = perf_counter_ns() - start_run
    finally:
        analyzer.close()
    if method == "analyze":
        results = [[t["surface"] for t in row] for row in results]
    sample = dict(init=(ready - start) / 1e9, first=(finish - ready) / 1e9,
                  init_and_first=(finish - start) / 1e9, steady=elapsed / 1e9)
    return sample, results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", default="balanced",
                        choices=("balanced", "refine", "practical", "swift", "full", "exact", "fast", "search"))
    parser.add_argument("--rounds", type=int, default=7)
    parser.add_argument("--repeat", type=int, default=5)
    args = parser.parse_args()
    if min(args.rounds, args.repeat) < 1:
        parser.error("--rounds and --repeat must be positive")
    files = sorted(Path(__file__).with_name("data").glob("*.txt"))
    docs = [line.decode() for p in files for line in p.read_bytes().splitlines()]
    size = sum(len(doc.encode()) for doc in docs)
    report = dict(vars(args), python=platform.python_version(),
                  cpus=sorted(os.sched_getaffinity(0)), lines=len(docs),
                  utf8_bytes_without_lf=size)
    samples = {"analyze": [], "wakati": []}
    reference = None
    for i in range(args.rounds):
        for method in sorted(samples, reverse=bool(i % 2)):
            sample, words = measure(method, docs, args.mode, args.repeat)
            if reference is None:
                reference = words
            elif words != reference:
                raise RuntimeError("inconsistent segmentation")
            samples[method].append(sample)
    report["words_sha256"] = hashlib.sha256(json.dumps(reference).encode()).hexdigest()
    for method, trials in samples.items():
        med = {k: median(t[k] for t in trials) for k in trials[0]}
        report[method] = dict(samples_s=trials, median_ms={k: s * 1e3 for k, s in med.items()},
                              median_MB_s=median(size * args.repeat / t["steady"] / 1e6
                                                 for t in trials))
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
