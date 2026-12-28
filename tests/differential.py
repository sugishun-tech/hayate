"""Check ties and path optimality against exhaustive enumeration, plus broken models."""
import itertools
import random
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from hayate import Analyzer
from reference import solve

rng=random.Random(0x5eed)
def compile_dict(tsv,model,*args,fail=False):
    p=subprocess.run([sys.executable,"tools/hayate-dict",*args,"-o",model,tsv],capture_output=True)
    assert (p.returncode!=0)==fail, p.stderr

def paths(tmp):
    tsv=tmp/"random.tsv"
    n=0
    for iteration in range(7):
        rows=[]
        for i,s in enumerate(["甲","乙","甲甲","甲乙","乙甲","乙乙","甲乙甲","乙甲乙","乙","甲甲"]):
            left,right,weight=(1,1,0) if not iteration else (rng.randint(1,5),rng.randint(1,5),rng.randrange(-300,301,50))
            rows.append(f"{s}\tL{i}\t名詞\t*\t*\t*\t{weight}\t{left}\t{right}\n")
        # Same context IDs, same weight, different lemma: the first row wins.
        rows.append(rows[0].replace('L0','last'))
        tsv.write_text(''.join(rows))
        base,alt=tmp/"base",tmp/"alt"
        compile_dict(tsv,base,"--sorted","--keep-all")
        compile_dict(tsv,alt,"--threshold","2")
        with Analyzer(base) as a,Analyzer(alt) as b:
            for size in range(1,7):
                for seq in itertools.product("甲乙",repeat=size):
                    text=''.join(seq)
                    expected=solve(text,tsv,base)
                    for impl in (a,b):
                        toks=impl.analyze(text,mode="exact")
                        actual=(impl.cost,[(t["surface"],t["lemma"]) for t in toks])
                        assert actual==expected,(iteration,text,expected,actual)
                    n+=1
    print(f"exhaustive oracle: {n} inputs x 2 compiled models OK")

def errors(tmp):
    model=tmp/"custom.hyd"
    t=tmp/"user.tsv"
    t.write_text('𠮷野テスト\t𠮷野テスト\t名詞\tヨシノテスト\t*\t*\t-1000\n')
    compile_dict(t,model)
    with Analyzer(model) as a:
        assert a.wakati('𠮷野テスト')==['𠮷野テスト']
        assert a.analyze('𠮷野テスト')[0]["reading"]=="ヨシノテスト"
    raw=model.read_bytes()
    for bad in ["bad","a b\tx\ty\tz\t*\t*\t5","a\tx\ty\tz\t*\t*\t-1000001","\0\tx\ty\tz\t*\t*\t0"]:
        t.write_text(bad)
        compile_dict(t,model,fail=True)
        assert model.read_bytes()==raw
    _,nodes,edges,words,_,_=struct.unpack_from("<6I",raw,8)
    word_base=32+65536*4+nodes*16+edges*8
    cases=[raw[:sz] for sz in (0,1,32,71,len(raw)-1)]
    for offset in (0,8,12,16,20,24,28,32,32+65536*4+8,word_base,word_base+words*8):
        b=bytearray(raw)
        struct.pack_into("<I",b,offset,0xffffffff)
        cases.append(b)
    for b in cases:
        model.write_bytes(b)
        try:
            with Analyzer(model): pass
        except ValueError: pass
        else: raise AssertionError("accepted corrupt model")
    print(f"dictionary: non-BMP, atomicity, {len(cases)} malformed files OK")

with tempfile.TemporaryDirectory() as d:
    paths(Path(d))
    errors(Path(d))
