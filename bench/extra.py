"""Native batch throughput over the same model and input across thread counts."""
import argparse
import ctypes as C
import json
import os
from pathlib import Path
from statistics import median
import sys
import time
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"python"))
import hayate as h

arg=argparse.ArgumentParser()
arg.add_argument("--cpus",default=",".join(map(str,sorted(os.sched_getaffinity(0))[:4])))
a=arg.parse_args()
cpus=list(map(int,a.cpus.split(",")))
corpus=Path("build/corpora/mixed9.txt")
result={}
os.sched_setaffinity(0,set(cpus))
result["batch"]={"cpus":cpus}
data=corpus.read_bytes().splitlines()*64
n=len(data)
total=sum(map(len,data))
docs=(h._Text*n)(*(h._Text(d,len(d)) for d in data))
bufs=[(h._Token*len(d))() for d in data]
outputs=(h._Output*n)(*(h._Output(b,len(b),0,0) for b in bufs))
result["batch"].update(docs=n,bytes=total)
with h.Analyzer() as a:
    times={k:[] for k in [1,2,4] if k<=len(cpus)}
    reference=None
    for r in range(8):
        for k in sorted(times,reverse=bool(r%2)):
            t=time.perf_counter_ns()
            status=h._batch(a._model,docs,outputs,n,k)
            elapsed=time.perf_counter_ns()-t
            h._check(status)
            assert all(o.status==0 for o in outputs)
            actual=b''.join(C.string_at(o.tokens,o.count*C.sizeof(h._Token)) for o in outputs)
            if reference is None: reference=actual
            assert actual==reference
            if r: times[k].append(total*1000/elapsed)
    result["batch"]["MB_s"]={k:{"median":median(v),"samples":v} for k,v in times.items()}
print(json.dumps(result,indent=2))
