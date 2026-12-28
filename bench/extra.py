"""Native batch throughput, first use and adversarial prefix density. No network."""
import argparse
import ctypes as C
import json
import os
from pathlib import Path
from statistics import median
import subprocess as sp
import sys
import tempfile
import time
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"python"))
import hayate as h

arg=argparse.ArgumentParser()
arg.add_argument("--cpus",default=",".join(map(str,sorted(os.sched_getaffinity(0))[:4])))
a=arg.parse_args()
cpus=list(map(int,a.cpus.split(",")))
corpus=Path("build/corpora/mixed9.txt")
model=Path("build/hayate.hyd")
result={}
os.sched_setaffinity(0,{cpus[0]})
with tempfile.TemporaryDirectory(dir="build") as tmp:
    root=Path(tmp)
    # Reopen a separate inode. Never drop global caches.
    copy=root/"cold.hyd"
    copy.write_bytes(model.read_bytes())
    result["startup_ms"]={"normal":[],"fadvise_dontneed":[]}
    for i in range(7):
        for cold in (True,False):
            if cold:
                with copy.open("rb") as source:
                    os.fsync(source.fileno())
                    os.posix_fadvise(source.fileno(),0,0,os.POSIX_FADV_DONTNEED)
            t=time.perf_counter_ns()
            with h.Analyzer(copy) as a:
                a.analyze("新宿駅近くの求人", "segment")
                elapsed=(time.perf_counter_ns()-t)/1e6
            result["startup_ms"]["fadvise_dontneed" if cold else "normal"].append(elapsed)
    # Every character starts up to 64 nested known words with four right IDs.
    tsv=root/"stress.tsv"
    out=root/"stress.hyd"
    text=root/"stress.txt"
    tsv.write_text("".join("語"*k+f"\t語\t名詞\tゴ\t*\t*\t1000\t{r}\t{r}\n"
                           for k in range(1,65) for r in range(1,5)))
    text.write_text("語"*6800+"\n")
    sp.run([sys.executable,"tools/hayate-dict","--keep-all","-o",out,tsv],check=True)
    # Large-input latency mode uses nine additional passes.
    result["stress"]=json.loads(sp.check_output(["build/speed",out,"exact",text,"20400","5"]))
    result["stress_merged"]=json.loads(sp.check_output(["build/merged",out,"exact",text,"20400","5"]))
    assert result["stress_merged"]["tokens"]==result["stress"]["tokens"]
    result["stress"]["candidates"]=sum(min(i,64)*4 for i in range(1,6801))
os.sched_setaffinity(0,set(cpus))
result["batch"]={"cpus":cpus}
data=corpus.read_bytes().splitlines()*64
n=len(data)
total=sum(map(len,data))
docs=(h._Text*n)(*(h._Text(d,len(d)) for d in data))
bufs=[(h._Token*len(d))() for d in data]
outputs=(h._Output*n)(*(h._Output(b,len(b),0,0) for b in bufs))
result["batch"].update(docs=n,bytes=total)
with h.Analyzer(model) as a:
    times={k:[] for k in [1,2,4] if k<=len(cpus)}
    reference=None
    for r in range(8):
        for k in sorted(times,reverse=bool(r%2)):
            t=time.perf_counter_ns()
            status=h._batch(a._m,docs,outputs,n,h._modes.index("exact"),k)
            elapsed=time.perf_counter_ns()-t
            h._check(status)
            assert all(o.status==0 for o in outputs)
            actual=b''.join(C.string_at(o.tokens,o.count*C.sizeof(h._Token)) for o in outputs)
            if reference is None: reference=actual
            assert actual==reference
            if r: times[k].append(total*1000/elapsed)
    result["batch"]["MB_s"]={k:{"median":median(v),"samples":v} for k,v in times.items()}
print(json.dumps(result,indent=2))
