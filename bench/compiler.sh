#!/bin/sh
# Run from the checkout root after make and python3 bench/prepare.py.
# No package installation or corpus retrieval. JSON on stdout, progress on stderr.
set -eu
: "${CPU:=6}"
exec taskset -c "$CPU" "${PYTHON:-python3}" - <<'PY'
import hashlib, json, os, platform, shutil, statistics, subprocess, sys, tempfile
from pathlib import Path

model = Path("build/hayate.hyd")
src = ["src/hayate.c", "src/io.c", "src/practical.c", "src/spans.c", "precision/precision.c", "tags/tags.c", "swift/swift.c", "balanced/balanced.c", "bench/speed.c"]
common = ["-O3", "-std=c17", "-Wall", "-Wextra", "-Iinclude", "-pthread"]
data = Path("build/corpora")
train = data / "livedoor.txt"
tests = [data / "mixed9.txt"]
if (data / "wikipedia.txt").is_file():
    tests.append(data / "wikipedia.txt")
if not train.is_file():
    # Keep the fallback training set out of mixed9: use one subset for training,
    # and replace mixed9 with the complementary hand-authored set(s) for evaluation.
    train = data / "tech.txt"
    tests[0] = data / "jobs.txt"
modes = ("exact", "full")
target = int(os.getenv("TARGET", "350000"))
half = int(os.getenv("HALF_ROUNDS", "4"))
if not 3 <= half <= 101 or not 1 <= target <= 1000000000:
    sys.exit("HALF_ROUNDS must be in 3..101 and TARGET in 1..1000000000")
tools = [("gcc", os.getenv("GCC", "gcc"))]
clang = os.getenv("CLANG", "clang")
profdata = os.getenv("PROFDATA", "llvm-profdata")
if os.getenv("WITH_CLANG", "auto") != "0":
    missing = [x for x in (clang, profdata, "ld.lld") if not shutil.which(x)]
    if not missing:
        tools.append(("clang", clang))
    elif os.getenv("WITH_CLANG") == "1":
        sys.exit(f"missing: {missing}")
    else:
        print("Clang group skipped; missing", missing, file=sys.stderr)

def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()

def state():
    return {str(p): sha(p) for p in [model, *src, "include/hayate.h", train, *tests]}

def run(cmd, **kw):
    return subprocess.check_output(cmd, text=True, **kw).strip()

def invoke(exe, mode, corpus, n, env=None):
    return json.loads(run([exe, model, mode, corpus, str(target), str(n)], env=env))

def median_mad(x):
    med = statistics.median(x)
    return med, statistics.median(abs(t - med) for t in x)

def benchmark(tmp):
    report = dict(cpu=sorted(os.sched_getaffinity(0)), platform=platform.platform(),
                  common_flags=common, train=str(train), eval=list(map(str, tests)),
                  sha256=state(), target_bytes=target, rounds_per_process=half,
                  compiler={}, builds={}, trials={}, outputs={})
    if sha(train) in {sha(p) for p in tests}:
        raise SystemExit("identical train/test files")
    builds = {}
    variants = {"base": [], "lto": ["-flto"], "native": ["-march=native"],
                "pgo": [], "combined": ["-flto", "-march=native"]}
    for family, cc in tools:
        report["compiler"][family] = run([cc, "--version"]).splitlines()[0]
        if family == "clang":
            report["compiler"]["profdata"] = run([profdata, "--version"]).splitlines()[0]
            report["compiler"]["lld"] = run(["ld.lld", "--version"]).splitlines()[0]
        for variant, flags in variants.items():
            name = family + "_" + variant
            print("building", name, file=sys.stderr, flush=True)
            root = tmp / name
            root.mkdir()
            exe = root / "speed"
            extra = (["-fuse-ld=lld"] if family == "clang" else []) + flags
            command = [cc, *common, *extra, *src, "-o", exe]
            gen, use = [], []
            if variant in ("pgo", "combined"):
                if family == "gcc":
                    gen = [f"-fprofile-generate={root}"]
                    use = [f"-fprofile-use={root}", "-Werror=missing-profile"]
                else:
                    gen = ["-fprofile-instr-generate"]
                    use = [f"-fprofile-instr-use={root}/merged.profdata",
                           "-Werror=profile-instr-out-of-date"]
                subprocess.run(command + gen, check=True)
                for mode in modes:
                    env = dict(os.environ, LLVM_PROFILE_FILE=f"{root}/{mode}.profraw")
                    invoke(exe, mode, train, 1, env)
                if family == "clang":
                    subprocess.run([profdata, "merge", "-o", root/"merged.profdata",
                                    *sorted(root.glob("*.profraw"))], check=True)
            subprocess.run(command + use, check=True)
            builds[name] = exe
            text_size = int(run(["size", exe]).splitlines()[-1].split()[0])
            report["builds"][name] = dict(extra_flags=extra, executable_bytes=exe.stat().st_size,
                                          text_bytes=text_size, sha256=sha(exe),
                                          profile_flags=[x.replace(str(root), "PROFILE_DIR") for x in gen+use])
    # Alternate toolchains; reverse the order on a second pass to counter linear drift.
    order = [family + "_" + v for v in variants for family, cc in tools]
    report["order"] = [order, order[::-1]]
    for pass_order in report["order"]:
        for name in pass_order:
            print("timing", name, file=sys.stderr, flush=True)
            for corpus in tests:
                for mode in modes:
                    r = invoke(builds[name], mode, corpus, half)
                    label = corpus.stem + "/" + mode
                    check = {k:r[k] for k in ("tokens", "docs", "bytes", "chars", "loops", "checksum")}
                    if report["outputs"].setdefault(label, check) != check:
                        raise SystemExit(f"output mismatch: {name} {label}")
                    result = report["trials"].setdefault(label, {}).setdefault(name, {})
                    result.setdefault("samples_MB_s", []).extend(r["samples_MB_s"])
    for label, builds in report["trials"].items():
        for name, result in builds.items():
            med, mad = median_mad(result["samples_MB_s"])
            base, _ = median_mad(builds[name.split("_")[0]+"_base"]["samples_MB_s"])
            result.update(median_MB_s=round(med, 6), mad_MB_s=round(mad, 6),
                          ratio_to_same_compiler=round(med/base, 6))
    if state() != report["sha256"]:
        sys.exit("input or source changed during compiler experiment")
    return report

Path("build/compiler").mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(dir="build/compiler") as name:
    print(json.dumps(benchmark(Path(name)), indent=2))
PY
