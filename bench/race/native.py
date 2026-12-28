"""Measure C API outside CLI formatting on the same mixed9 sample."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cpu",type=int,default=2)
    args=parser.parse_args()
    if args.cpu not in os.sched_getaffinity(0):
        parser.error("select an available CPU")
    buf = b"".join(p.read_bytes() for p in sorted(Path("bench/data").glob("*.txt")))
    input_file = Path("build/race-mixed9.txt")
    input_file.write_bytes(buf)
    result = {"source_sha256":hashlib.sha256(buf).hexdigest(),"cpu":args.cpu,"measurements":{}}
    for mode in ("swift","balanced","refine","practical"):
        for name in (mode+"-segment",mode):
            cmd = ["taskset","-c",str(args.cpu),"build/speed","models",name,str(input_file),"2000000","7"]
            result["measurements"][name] = json.loads(subprocess.check_output(cmd))
    print(json.dumps(result,indent=2))
if __name__=="__main__":
    main()
