"""Offline trainer. Uses local Juman-style dictionary CSV and JAG train/dev splits."""
import argparse
import array
import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys
import tempfile
from lex import compile_lex

def write_data(path,out):
    with open(path,encoding='utf-8-sig') as f,open(out,'wb') as g:
        sent=[]
        for line in f:
            line=line.rstrip('\n')
            if not line: continue
            if line=='EOS':
                if not sent: continue
                x=''.join(sent)
                if len(x)>65535: raise ValueError('record longer than 65535')
                g.write(struct.pack('<I',len(x)))
                g.write(array.array('I',map(ord,x)))
                g.write(b''.join(bytes(len(w)-1)+b'\1' for w in sent))
                sent=[]
            else:
                w,sep,_=line.partition('\t')
                if not sep or not w: raise ValueError('invalid JAG input')
                sent.append(w)
        if sent: raise ValueError('EOS missing')

def main():
    p=argparse.ArgumentParser()
    p.add_argument('source',type=Path)
    p.add_argument('-o','--output',type=Path,default=Path('build/precision/model.hpb'))
    p.add_argument('--work',type=Path,default=Path('build/precision'))
    p.add_argument('--cost',type=float,default=.18)
    p.add_argument('--epochs',type=int,default=20)
    p.add_argument('--short-units', action='store_true',
                   help='Use learned cuts without JUMAN-specific post-processing')
    a=p.parse_args()
    if sys.byteorder!='little': raise ValueError('little endian only')
    if not (1<=a.epochs<=500 and .00001<=a.cost<=100):
        p.error("invalid hyperparameters")
    a.work.mkdir(parents=True,exist_ok=True)
    a.output.parent.mkdir(parents=True,exist_ok=True)
    root=Path(__file__).resolve().parent
    compile_lex(a.source/'dict',a.work/'lex')
    for part in ['train','dev']: write_data(a.source/(part+'.JAG'),a.work/part)
    exe=a.work/'fit'
    subprocess.run(shlex.split(os.getenv('CC','cc'))+['-std=c17','-O3','-Wall','-Wextra',str(root/'train.c'),str(root/'precision.c'),'-lm','-o',str(exe)],check=True)
    # Replacing a model inode leaves existing read-only mappings intact.
    with tempfile.TemporaryDirectory(dir=a.output.parent) as temp:
        candidate=Path(temp)/'model'
        subprocess.run([str(exe.resolve()),str(a.work/'lex'),str(a.work/'train'),str(a.work/'dev'),
            str(candidate),str(a.cost),str(a.epochs)],check=True)
        if a.short_units:
            with candidate.open('r+b') as fp:
                fp.seek(12)
                fp.write(struct.pack('<I', 1))
        os.replace(candidate,a.output)
if __name__=='__main__': main()
