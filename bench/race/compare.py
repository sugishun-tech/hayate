"""Match a run.py accuracy report with a run.py or cpu_time.py speed report."""
import argparse
import json
from pathlib import Path
from statistics import median


def compare(accuracy, speed, mode):
    if accuracy["task"] != "accuracy" or speed.get("task", "speed") != "speed":
        raise ValueError("expected accuracy then speed")
    for key in ("dataset", "sample_bytes", "sample_sha256", "cpu"):
        if accuracy[key] != speed[key]:
            raise ValueError(f"different {key}")
    cpu_time = "helper_sha256" in speed
    if accuracy["harness_sha256"] != speed["helper_sha256" if cpu_time else "harness_sha256"]:
        raise ValueError("different benchmark code")
    # The accuracy run also fingerprints training data and gold annotations.
    for path, identity in speed["files"].items():
        if accuracy["files"].get(path) != identity:
            raise ValueError(f"different file: {path}")
    engines = accuracy["engines"]
    if mode not in engines or set(engines) != set(speed["engines"]):
        raise ValueError("measure the same engines, including the selected mode")
    if speed["bytes_per_trial"] != speed["sample_bytes"] * speed["copies"]:
        raise ValueError("unexpected trial size")

    rows, times = {}, {}
    for name in engines:
        scores = accuracy["all"][name]
        rows[name] = {"word_f1": scores["word"]["f1"]}
        if "joint" in scores:
            rows[name]["joint_f1"] = scores["joint"]["f1"]
        for fmt in ("wakati", "full"):
            label = name + "/" + fmt
            measured = speed["commands" if cpu_time else "results"][label]
            for key in ("argv", "output_sha256"):
                if measured[key] != accuracy["outputs"][label][key]:
                    raise ValueError(f"{label}: different {key}")
            if name == mode:
                cmd = measured["argv"]
                if cmd[cmd.index("-m")+1] != mode:
                    raise ValueError(f"{label}: wrong -m argument")
            seconds = ([r[label]["wall"] for r in speed["seconds"]]
                       if cpu_time else measured["seconds"])
            if len(seconds) != speed["rounds"] or not seconds or min(seconds) <= 0:
                raise ValueError(f"{label}: invalid timings")
            times[name,fmt] = seconds
            rows[name][fmt + "_MB_s"] = median(speed["bytes_per_trial"]/t/1e6 for t in seconds)

    differences = {}
    for name in engines:
        if name == mode:
            continue
        delta = {}
        for key in ("word_f1", "joint_f1"):
            if key in rows[mode] and key in rows[name]:
                delta[key + "_pp"] = 100*(rows[mode][key] - rows[name][key])
        for fmt in ("wakati", "full"):
            paired = zip(times[name,fmt], times[mode,fmt])
            delta[fmt + "_ratio"] = median(ref/candidate for ref,candidate in paired)
        differences[name] = delta
    return dict(dataset=accuracy["dataset"], mode=mode, rounds=speed["rounds"],
                engines=rows, mode_vs=differences)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("accuracy", type=Path)
    parser.add_argument("speed", type=Path)
    parser.add_argument("--mode", required=True, help="one Hayate mode, e.g. balanced")
    args = parser.parse_args()
    try:
        reports = [json.loads(p.read_text(encoding="utf8")) for p in (args.accuracy,args.speed)]
        print(json.dumps(compare(*reports,args.mode), indent=2))
    except (ValueError, KeyError, IndexError) as exc:
        parser.error(f"cannot match reports: {exc}")
