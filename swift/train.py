"""Read annotated sentences, retaining only anonymous codepoint gaps for the trainer."""
import argparse
import sys
import struct
from pathlib import Path

def convert(path):
    segment=[]
    for line in path.read_text(encoding='utf8').splitlines():
        if line=='EOS':
            if segment:
                if len(segment)>8192:
                    raise ValueError('sentence too long')
                yield [len(segment),*segment]
            segment=[]
        elif line:
            word, _ = line.split('\t',1)
            if not word: raise ValueError('empty token')
            segment.extend(ord(c)<<1 for c in word)
            segment[-1]|=1
    if segment: raise ValueError('missing EOS')

if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('folder',type=Path,help='directory with train.JAG and dev.JAG')
    args=p.parse_args()
    for split in ('train','dev'):
        for row in convert(args.folder/(split+'.JAG')):
            sys.stdout.buffer.write(struct.pack('<%dI'%len(row),*row))
        sys.stdout.buffer.write(bytes(4))
