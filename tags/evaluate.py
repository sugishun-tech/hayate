#!/usr/bin/env python3
"""Measure tagging conditioned on annotated spans; not end-to-end accuracy."""
from collections import Counter
import argparse
import ctypes as C
import json
from pathlib import Path
import subprocess
import sys
sys.dont_write_bytecode=True
from train import corpus

class Token(C.Structure):
    _fields_=[("start",C.c_uint32),("end",C.c_uint32),("id",C.c_uint32)]

class Feature(C.Structure):
    _fields_=[(k,C.c_char_p) for k in ("lemma","pos","reading","ctype","cform")]+[("unknown",C.c_int)]

def evaluate(model,dev,errors,local=False):
    so=Path("build/tags/libtag.so")
    so.parent.mkdir(exist_ok=True,parents=True)
    subprocess.run(["cc","-std=c17","-Wall","-Wextra","-Wpedantic","-O3","-fPIC","-shared","-Iinclude","tags/tags.c","-o",so],check=True)
    lib=C.CDLL(str(so))
    lib.ht_load.argtypes=[C.c_char_p]
    lib.ht_load.restype=C.c_void_p
    lib.ht_destroy.argtypes=[C.c_void_p]
    lib.ht_destroy.restype=None
    lib.ht_tag.argtypes=[C.c_void_p,C.c_char_p,C.POINTER(Token),C.c_size_t]
    lib.ht_get.argtypes=[C.c_void_p,C.c_uint32,C.POINTER(Feature)]
    lib.ht_subpos.argtypes=[C.c_void_p,C.c_uint32]
    lib.ht_subpos.restype=C.c_char_p
    lib.ht_line.argtypes=[C.c_void_p,C.c_uint32,C.POINTER(C.c_size_t)]
    lib.ht_line.restype=C.c_void_p
    lib.ht_reading.argtypes=[C.c_char_p,C.c_size_t,C.c_char_p,C.c_size_t]
    m=lib.ht_load(bytes(model))
    if not m: raise ValueError("invalid model")
    rows=Counter()
    correct=Counter()
    total=unknown=formatted=docs=0
    for doc in corpus(dev):
        docs+=1
        raw=bytearray()
        tokens=(Token*len(doc))()
        for i,(s,_) in enumerate(doc):
            tokens[i].start=len(raw)
            raw.extend(s.encode())
            tokens[i].end=len(raw)
        if local:
            for i in range(len(doc)):
                if lib.ht_tag(m,bytes(raw),C.cast(C.byref(tokens,i*C.sizeof(Token)),C.POINTER(Token)),1):
                    raise ValueError("failed tag")
        elif lib.ht_tag(m,bytes(raw),tokens,len(doc)): raise ValueError("failed tag")
        for i,(s,tag) in enumerate(doc):
            total+=1
            f=Feature()
            z=tokens[i].id
            assert lib.ht_get(m,z,C.byref(f))==0
            sub=lib.ht_subpos(m,z)
            pred=tuple(v.decode() for v in (f.pos,sub,f.ctype,f.cform,f.lemma,f.reading))
            if f.unknown or pred[4]=='*': pred=pred[:4]+(s,pred[5])
            if f.unknown:
                text=s.encode()
                kana=C.create_string_buffer(len(text)+1)
                if not lib.ht_reading(text,len(text),kana,len(kana)):
                    pred=pred[:5]+(kana.value.decode(),)
            unknown+=f.unknown
            n=C.c_size_t()
            p=lib.ht_line(m,z,C.byref(n))
            if p:
                row=C.string_at(p,n.value)
                assert row==('\t'+'\t'.join((pred[4],pred[0],pred[5],pred[2],pred[3]))+'\t0\n').encode(),(pred,row)
                formatted+=1
            for j,key in enumerate(['pos','pos_sub','pos_sub_ct','pos_sub_ct_cf','all_except_yomi','all'],1):
                correct[key]+=pred[:j]==tag[:j]
            for j,key in enumerate(('pos','sub','ct','cf','lemma','yomi')):
                if j: correct[key]+=pred[j]==tag[j]
            correct['conjugation']+=pred[2:4]==tag[2:4]
            correct['cli']+=pred[:1]+pred[2:]==tag[:1]+tag[2:]
            if pred[:4]!=tag[:4]: rows[s,pred[:2],tag[:2]]+=1
    lib.ht_destroy(m)
    return dict(docs=docs,tokens=total,unknown=unknown,formatted=formatted,correct=dict(correct),
                accuracy={k:v/total for k,v in correct.items()},errors=rows.most_common(errors))
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("model",type=Path)
    p.add_argument("dev",type=Path)
    p.add_argument("--errors",type=int,default=0)
    p.add_argument("--isolate",action="store_true")
    args=p.parse_args()
    print(json.dumps(evaluate(args.model,args.dev,args.errors,args.isolate),ensure_ascii=False,indent=2))
