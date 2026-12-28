"""Native one-worker benchmarks. Timed regions contain no text I/O."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics as stats
import subprocess as sp
import sys

p=argparse.ArgumentParser()
p.add_argument("--cpu",type=int,default=min(os.sched_getaffinity(0)))
p.add_argument("--target",type=int,default=1000000)
p.add_argument("--rounds",type=int,default=7)
p.add_argument("--variants",action="store_true")
p.add_argument("--mecab",type=Path,help="UTF-8 MeCab dictionary; requires make build/compare")
p.add_argument("--out",type=Path,default=Path("build/bench.json"))
p.add_argument("--baseline",type=Path,help="fail on >20%% regression on comparable hardware")
a=p.parse_args()
os.sched_setaffinity(0,{a.cpu})
c=Path("build/corpora")
inputs=json.loads((c/"manifest.json").read_text())
results={"cpu":a.cpu,"rounds":a.rounds,"target":a.target,"inputs":inputs,"runs":{}}
def measure(k,mode,exe="speed",model="hayate",label=None,target=None):
    path=Path("build")/(model+".hyd") if model else a.mecab
    name=f"{k}/{label or mode}"
    r=json.loads(sp.check_output(["build/"+exe,str(path),mode,str(c/(k+".txt")),
                                  str(target or a.target),str(a.rounds)]))
    samples=r["samples_MB_s"]
    r["mad_MB_s"]=stats.median(abs(x-r["MB_s"]) for x in samples)
    r.update(exe=exe,model=model or "mecab",mode=mode)
    r["dict_bytes"]=path.stat().st_size if model else sum(f.stat().st_size for f in path.iterdir() if f.is_file())
    print(name,round(r["MB_s"],3),"+/-",round(r["mad_MB_s"],3),file=sys.stderr,flush=True)
    results["runs"][name]=r
    a.out.write_text(json.dumps(results,indent=2)+"\n")
    return r
for k in ["mixed9","jobs","query","wikipedia","livedoor","long","dense","ascii_run",
          "mixed","news","novel","oov","sns","spoken","tech"]:
    if k not in inputs: continue
    modes=["exact","fast","search","full"]
    if k=="mixed9": modes+=["segment","point"]
    if k in ("dense","ascii_run","long"): modes=["exact","fast"]
    for mode in modes:
        measure(k,mode,target=a.target if k in ("mixed9","livedoor","wikipedia","jobs","query") else min(a.target,300000))
    if a.mecab and k in ("mixed9","livedoor","wikipedia","jobs","query"):
        measure(k,"mecab",exe="compare",model=None)
    if a.variants and k in ("mixed9","livedoor"):
        for exe,model,label in [("speed","sorted","sorted"),("speed","all","unpruned"),
                                ("merged","hayate","merged"),("linked","hayate","linked"),
                                ("speed","mini","mini")]:
            r=measure(k,"exact",exe,model,label)
            if model!="mini" and r["tokens"]!=results["runs"][k+"/exact"]["tokens"]:
                sys.exit("token count mismatch: "+label)
if a.baseline:
    ref=json.loads(a.baseline.read_text())
    for k in ["mixed9/exact","mixed9/fast","jobs/search","query/search"]:
        if inputs[k.split('/')[0]] != ref["inputs"][k.split('/')[0]]:
            sys.exit("input changed")
        if results["runs"][k]["MB_s"]<ref["runs"][k]["MB_s"]*0.8:
            sys.exit("possible regression: "+k)
