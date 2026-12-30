"""Tagged native performance after make build/speed && python3 bench/prepare.py.

Use bench/race/run.py for comparisons with other analyzers.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
from statistics import median
import subprocess
import sys


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def measure(name, target, rounds):
    path = Path("build/corpora") / (name + ".txt")
    row = json.loads(subprocess.check_output(["build/speed", "models", path,
                                              str(target), str(rounds)]))
    row["mad_MB_s"] = median(abs(x - row["MB_s"]) for x in row["samples_MB_s"])
    print(name, round(row["MB_s"], 3), "+/-", round(row["mad_MB_s"], 3), file=sys.stderr)
    return row


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cpu", type=int, default=min(os.sched_getaffinity(0)))
    p.add_argument("--target", type=int, default=1000000)
    p.add_argument("--rounds", type=int, default=7)
    p.add_argument("--out", type=Path, default=Path("build/bench.json"))
    p.add_argument("--baseline", type=Path, help="check a previous report on comparable hardware")
    p.add_argument("--limit", type=float, default=0.2, help="maximum relative slowdown")
    args = p.parse_args()
    if not 0 <= args.limit < 1 or not 1 <= args.rounds <= 101 or not 1 <= args.target <= 10**9:
        p.error("invalid limit, rounds or target")
    if args.baseline and args.out.resolve() == args.baseline.resolve():
        p.error("output and baseline must be different files")
    os.sched_setaffinity(0, {args.cpu})
    directory = Path("build/corpora")
    manifest = json.loads((directory / "manifest.json").read_text())
    paths = {k: directory / (k + ".txt") for k in manifest if k not in ("wiki_html", "ldcc")}
    inputs = {k: sha(path) for k, path in paths.items()}
    if not inputs or any(inputs[k] != manifest[k] for k in inputs):
        sys.exit("input changed, rerun bench/prepare.py")
    models = {name: sha(Path("models") / name) for name in ("refine.bin", "tags.bin")}
    result = dict(cpu=args.cpu, rounds=args.rounds, target=args.target,
                  models=models, inputs=inputs, runs={})
    if args.baseline:
        ref = json.loads(args.baseline.read_text())
        if any(ref.get(k) != v for k, v in result.items() if k != "runs"):
            sys.exit("different inputs, models, CPU, target or rounds")
    failed = []
    for name in paths:
        row = measure(name, args.target, args.rounds)
        result["runs"][name] = row
        if args.baseline:
            old = ref["runs"][name]
            if (row["MB_s"] < old["MB_s"] * (1 - args.limit) or
                    any(row[k] != old[k] for k in ("tokens", "checksum"))):
                failed.append(name)
    args.out.write_text(json.dumps(result, indent=2) + "\n")
    if failed:
        sys.exit("check performance or output changes in " + ", ".join(failed))


if __name__ == "__main__":
    main()
