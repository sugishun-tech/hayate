"""Match a run.py accuracy report with a run.py or cpu_time.py speed report."""
import argparse
import json
from math import isfinite
from pathlib import Path
from statistics import median

from run import ENGINES, MECAB


def compare(accuracy, speed):
    cpu_time = "helper_sha256" in speed
    if accuracy["task"] != "accuracy" or (not cpu_time and speed["task"] != "speed"):
        raise ValueError("expected accuracy then speed")
    for key in ("dataset", "sample_bytes", "sample_sha256", "input_files", "cpu", "engines", "files"):
        if accuracy[key] != speed[key]:
            raise ValueError(f"different {key}")
    if accuracy["harness_sha256"] != speed["helper_sha256" if cpu_time else "harness_sha256"]:
        raise ValueError("different benchmark code")
    engines = accuracy["engines"]
    if ("hayate" not in engines or not set(engines) <= set(ENGINES)
            or len(engines) < 2 or len(set(engines)) != len(engines)):
        raise ValueError("measure hayate and at least one reference")
    if speed["bytes_per_trial"] != speed["sample_bytes"] * speed["copies"] or speed["copies"] < 1:
        raise ValueError("unexpected trial size")

    rows, times = {}, {}
    for name in engines:
        scores = accuracy["all"][name]
        rows[name] = {"word_f1": scores["word"]["f1"]}
        if accuracy["dataset"] in ("dev", "test") and name != "mecab":
            rows[name]["joint_f1"] = scores["joint"]["f1"]
        if not all(0 <= x <= 1 for x in rows[name].values()):
            raise ValueError(f"{name}: invalid F1")
        full = accuracy["outputs"][name+"/full"]["argv"]
        if name == "hayate" and full != ["taskset", "-c", str(accuracy["cpu"]), "build/hayate"]:
            raise ValueError("expected the unmodified hayate command")
        for fmt in ("wakati", "full"):
            label = name + "/" + fmt
            measured = speed["commands" if cpu_time else "results"][label]
            for key in ("argv", "output_sha256"):
                if measured[key] != accuracy["outputs"][label][key]:
                    raise ValueError(f"{label}: different {key}")
            flag = "-Owakati" if name in MECAB else "-w"
            if fmt == "wakati" and measured["argv"] != full + [flag]:
                raise ValueError(f"{label}: unexpected command")
            seconds = ([r[label]["wall"] for r in speed["seconds"]]
                       if cpu_time else measured["seconds"])
            if len(seconds) != speed["rounds"] or not seconds or not all(
                    isfinite(t) and t > 0 for t in seconds):
                raise ValueError(f"{label}: invalid timings")
            times[name,fmt] = seconds
            rows[name][fmt + "_MB_s"] = median(speed["bytes_per_trial"]/t/1e6 for t in seconds)

    differences = {}
    for name in engines:
        if name == "hayate":
            continue
        delta = {}
        for key in ("word_f1", "joint_f1"):
            if key in rows[name]:
                delta[key + "_pp"] = 100*(rows["hayate"][key] - rows[name][key])
        delta["higher_accuracy"] = all(value > 0 for value in delta.values())
        faster = True
        for fmt in ("wakati", "full"):
            paired = zip(times[name,fmt], times["hayate",fmt])
            ratio = median(ref/candidate for ref,candidate in paired)
            delta[fmt + "_ratio"] = ratio
            key = fmt + "_MB_s"
            faster &= ratio > 1 and rows["hayate"][key] > rows[name][key]
        delta["faster_both"] = faster
        differences[name] = delta

    # Missing references leave the corresponding goal unevaluated.
    baselines = [differences[k] for k in MECAB if k in differences]
    minimum = stretch = None
    if baselines:
        minimum = all(d["higher_accuracy"] and d["faster_both"] for d in baselines)
        if "jagger" in differences:
            stretch = minimum and differences["jagger"]["faster_both"]
    return dict(dataset=accuracy["dataset"], rounds=speed["rounds"], engines=rows,
                hayate_vs=differences, goals=dict(minimum=minimum, stretch=stretch))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("accuracy", type=Path)
    parser.add_argument("speed", type=Path)
    parser.add_argument("--require", choices=("minimum", "stretch"),
                        help="exit with status 1 if the goal is unmet or unevaluated")
    args = parser.parse_args()
    try:
        reports = [json.loads(p.read_text(encoding="utf8")) for p in (args.accuracy,args.speed)]
        result = compare(*reports)
    except (ValueError, KeyError, IndexError, TypeError) as exc:
        parser.error(f"cannot match reports: {exc}")
    print(json.dumps(result, indent=2))
    if args.require and not result["goals"][args.require]:
        raise SystemExit(1)
