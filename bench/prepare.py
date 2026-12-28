"""Create local workloads from the supplied fixtures and optional *local* corpora."""
import argparse
import hashlib
from html.parser import HTMLParser
import json
from pathlib import Path
import re
import tarfile

class Extract(HTMLParser):
    def __init__(self):
        super().__init__()
        self.data = []
        self.paragraph = None
        self.skip = 0

    def handle_starttag(self,tag,attrs):
        if tag == "p":
            self.paragraph = []
        if tag in {"script","style","sup","math"}:
            self.skip += 1

    def handle_endtag(self,tag):
        if tag == "p" and self.paragraph is not None:
            s = " ".join("".join(self.paragraph).split())
            if len(s) > 40:
                self.data.append(s)
            self.paragraph = None
        if tag in {"script","style","sup","math"}:
            self.skip = max(0,self.skip-1)

    def handle_data(self,chunk):
        if self.paragraph is not None and not self.skip:
            self.paragraph.append(chunk)

def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()

p = argparse.ArgumentParser()
p.add_argument("--wiki",type=Path,help="saved Wikipedia HTML")
p.add_argument("--news",type=Path,help="ldcc-20140209.tar.gz")
args=p.parse_args()
dest = Path("build/corpora")
dest.mkdir(exist_ok=True,parents=True)
corpora = {f.stem:f.read_text() for f in sorted(Path("bench/data").glob("*.txt"))}
corpora["mixed9"]="".join(corpora.values())
corpora["long"]="".join(corpora["mixed9"].splitlines())*64+"\n"
corpora["dense"]="生"*8192+"\n"
corpora["ascii_run"]="X"*1048576+"\n"
hashes={}
if args.wiki:
    h = Extract()
    h.feed(args.wiki.read_text())
    if not h.data: raise ValueError("no paragraphs")
    corpora["wikipedia"]="\n".join(h.data)+"\n"
    hashes["wiki_html"]=digest(args.wiki)
if args.news:
    with tarfile.open(args.news) as f:
        # First 32 articles per category in sorted member order.
        seen={}
        docs=[]
        for member in sorted(f,key=lambda m:m.name):
            if not member.isfile() or not re.search(r'-[0-9]+\.txt$',member.name):
                continue
            k=member.name.rsplit('/',1)[0]
            if seen.get(k,0)>=32: continue
            lines=f.extractfile(member).read().decode().splitlines()
            docs.append(" ".join(s.strip() for s in lines[2:] if s.strip()))
            seen[k]=seen.get(k,0)+1
        if not docs: raise ValueError("no news")
        corpora["livedoor"]="\n".join(docs)+"\n"
    hashes["ldcc"]=digest(args.news)
for k,s in corpora.items():
    file=dest/(k+".txt")
    file.write_text(s)
    hashes[k]=digest(file)
(dest/"manifest.json").write_text(json.dumps(hashes,indent=2)+"\n")
