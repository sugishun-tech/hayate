"""Convert only dictionary data. No analyzer or external dependencies."""
import csv
from pathlib import Path
import sys

src = Path(sys.argv[1])
for file in sorted(src.glob('*.csv')):
    with file.open(encoding='euc_jp', newline='') as f:
        for s, l, r, w, pos, p1, p2, p3, ct, cf, base, reading, pron in csv.reader(f):
            if not any(c.isspace() for c in s):
                print(s,base,pos,reading,ct,cf,w,l,r,sep='\t')
