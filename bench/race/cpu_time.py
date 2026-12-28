"""Paired CLI throughput with process CPU time and elapsed time (Linux).
Run without other child processes. Includes launch, setup, parsing, output and exit.
"""
import json
import os
from pathlib import Path
import resource
import subprocess
import tempfile
from time import perf_counter_ns
from run import parse, setup, fingerprints, lines, checked_output, sha, summary

def child_seconds():
    r = resource.getrusage(resource.RUSAGE_CHILDREN)
    return r.ru_utime + r.ru_stime

def main():
    a = parse()
    if a.task != "speed":
        raise SystemExit("Specify --task speed")
    _, commands, paths, sources, data = setup(a)
    pre = fingerprints(paths)
    diagnostics,_ = checked_output(commands,data,lines(data))
    copies = (a.mib*1048576+len(data)-1)//len(data)
    size = copies*len(data)
    rows = []
    with tempfile.TemporaryFile() as inp, open(os.devnull,"wb") as sink:
        for _ in range(copies):
            inp.write(data)
        inp.flush()
        for r in range(-1,a.rounds):
            pivot = max(r,0) % len(a.engines)
            engines = a.engines[pivot:]+a.engines[:pivot]
            if r>=0 and (r//len(engines))%2: engines.reverse()
            formats = a.formats if r%2==0 else a.formats[::-1]
            row = {}
            for fmt in formats:
                for name in engines:
                    inp.seek(0)
                    cpu = child_seconds()
                    t0 = perf_counter_ns()
                    subprocess.run(commands[name,fmt],stdin=inp,stdout=sink,check=True)
                    dt = (perf_counter_ns()-t0)*1e-9
                    dc = child_seconds()-cpu
                    if inp.tell()!=size or dc<=0:
                        raise ValueError("Invalid measurement")
                    row[name+"/"+fmt] = {"wall":dt,"cpu":dc}
            if r>=0: rows.append(row)
    if fingerprints(paths)!=pre:
        raise ValueError("Executables or models changed during the trial")
    stats = {}
    for label in diagnostics:
        first = a.engines[0]+"/"+label.split("/")[1]
        for key in ["wall","cpu"]:
            stats.setdefault(label,{})[key] = {
                "MB_s":summary([size/1e6/r[label][key] for r in rows]),
                "ratio":summary([r[first][key]/r[label][key] for r in rows])}
    print(json.dumps(dict(files=pre,commands=diagnostics,engines=a.engines,cpu=a.cpu,
                          input_files=list(map(str,sources)),dataset=a.dataset,sample_sha256=sha(data),
                          sample_bytes=len(data),bytes_per_trial=size,warmups=1,rounds=len(rows),
                          copies=copies,seconds=rows,stats=stats,
                          runner_sha256=sha(Path(__file__).read_bytes()),
                          helper_sha256=sha(Path(__file__).with_name("run.py").read_bytes())),
                     indent=2,ensure_ascii=False))
if __name__=="__main__":
    main()
