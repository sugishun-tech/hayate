"""Compare exact variants in balanced blocks. Optional separate baseline binary."""
import argparse
import hashlib
import json
import os
from pathlib import Path
from random import Random
import statistics
import subprocess
import sys

p=argparse.ArgumentParser()
p.add_argument("--cpu",type=int,default=min(os.sched_getaffinity(0)))
p.add_argument("--baseline",help="Path to a previous build of bench/speed.c")
p.add_argument("--corpus",default="mixed9")
p.add_argument("--rounds",type=int,default=10)
args=p.parse_args()
if args.rounds<4: p.error("at least four rounds")
os.sched_setaffinity(0,{args.cpu})
ref="build/hayate.hyd"
cases=[("default","build/speed",ref)]
if args.baseline:
    cases.append(("baseline",args.baseline,ref))
else:
    cases.extend([("linked","build/linked",ref),("merged","build/merged",ref),
                  ("sorted","build/speed","build/sorted.hyd"),("all","build/speed","build/all.hyd")])
doc=Path("build/corpora")/(args.corpus+".txt")
rng=Random(6019)
checks=set()
blocks=[]
for i in range(args.rounds):
    row={}
    order=cases[i%len(cases):]+cases[:i%len(cases)]
    if (i//len(cases))%2: order.reverse()
    for label,exe,dic in order:
        r=json.loads(subprocess.check_output([exe,dic,"exact",doc,"700000","1"]))
        checks.add((r["tokens"],r["checksum"]))
        row[label]=r["MB_s"]
    blocks.append(row)
if len(checks)!=1: sys.exit("output count or byte checksum changed")
comparisons={}
for name,*_ in cases[1:]:
    ratios=[row["default"]/row[name] for row in blocks]
    samples=sorted(statistics.median(rng.choices(ratios,k=len(ratios))) for _ in range(5000))
    comparisons[name]=dict(median_ratio=statistics.median(ratios),
                           bootstrap_95=[samples[125],samples[4874]],wins=sum(x>1 for x in ratios))
result=dict(corpus=args.corpus,cpu=args.cpu,sha256=hashlib.sha256(doc.read_bytes()).hexdigest(),
            executables={key:hashlib.sha256(Path(exe).read_bytes()).hexdigest() for key,exe,_ in cases},
            blocks_MB_s=blocks,default_over=comparisons)
print(json.dumps(result,indent=2))
if args.baseline and comparisons["baseline"]["bootstrap_95"][1]<0.8:
    sys.exit("paired throughput below 80% of baseline")
