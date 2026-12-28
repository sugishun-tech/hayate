"""Quick per-machine smoke check. Use the same compiled model and CPU."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
p=argparse.ArgumentParser()
p.add_argument('--cpu',type=int,default=min(os.sched_getaffinity(0)))
p.add_argument('--baseline',type=Path,required=True)
p.add_argument('--out',type=Path,default=Path('build/regression.json'))
p.add_argument('--limit',type=float,default=0.2)
a=p.parse_args()
os.sched_setaffinity(0,{a.cpu})
baseline=json.loads(a.baseline.read_text())
corpora=Path('build/corpora')
hashes=json.loads((corpora/'manifest.json').read_text())
runs={}
failed=False
for name in ['mixed9/exact','mixed9/fast','jobs/search','query/search']:
    corpus,mode=name.split('/')
    old=baseline['runs'][name]
    if hashes[corpus]!=baseline['inputs'][corpus]: sys.exit('different input: '+corpus)
    new=json.loads(subprocess.check_output(['build/speed','build/hayate.hyd',mode,
                  corpora/(corpus+'.txt'),'1500000','7']))
    runs[name]=new
    ratio=new['MB_s']/old['MB_s']
    print(name,'%.3fx'%ratio)
    if old['tokens']!=new['tokens'] or ratio<1-a.limit: failed=True
a.out.write_text(json.dumps(dict(cpu=a.cpu,inputs=hashes,runs=runs),indent=2)+'\n')
if failed: sys.exit('check output counts, CPU load and possible performance regression')
