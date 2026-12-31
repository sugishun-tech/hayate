"""Compile dictionary surfaces to a minimized acyclic recognizer with coarse tags.
The build consumes only a local UTF-8, Juman-style CSV lexicon.
"""
import array
import csv
from struct import pack
import sys

tags = {'名詞':1,'動詞':2,'形容詞':3,'副詞':4,'判定詞':5,'助詞':6,'助動詞':7,
        '接頭辞':8,'接尾辞':9,'連体詞':10,'接続詞':11,'指示詞':12,'感動詞':13,'特殊':14}
noun = {'サ変名詞':15,'人名':16,'組織名':16,'地名':16,'形式名詞':17,'時相名詞':18,'数詞':19}
def classify(row):
    pos=tags.get(row[4],20)
    if pos==1: return noun.get(row[5],pos)
    if pos==9 and '助数辞' in row[5]: return 21
    return pos

def compile_lex(src,dest):
    words={}
    with open(src,encoding='utf-8-sig') as f:
        for row in csv.reader(f):
            if len(row)<10 or not 1<=len(row[0])<=8 or row[0].isspace() or max(row[0])>'\uffff': continue
            pos=classify(row)
            # Keep the first class for ambiguity. CSV order is deterministic.
            words.setdefault(row[0],pos)
    if not words: raise ValueError('no valid entries')
    # Incremental suffix sharing, children already visited when interned.
    labels=[()]
    intern={():0}
    def add(edges,tag):
        shape=tuple(edges)
        i=intern.get(shape)
        if i is None:
            i=len(labels)
            labels.append(shape)
            intern[shape]=i
        return (tag<<24)|i
    spine=[([],0)]
    prev=''
    def unwind(n):
        while len(spine)>n+1:
            i=add(*spine.pop())
            spine[-1][0].append((ord(prev[len(spine)-1]),i))
    for s in sorted(words):
        common=0
        for a,b in zip(prev,s):
            if a!=b: break
            common+=1
        unwind(common)
        for _ in range(common,len(s)-1): spine.append(([],0))
        spine.append(([],words[s]))
        prev=s
    unwind(0)
    root=array.array('I',[0])*65536
    for cp,v in spine[0][0]:
        if cp<len(root): root[cp]=v
    if len(labels)>=1<<24: raise ValueError('too many nodes')
    # Allocate every state's unique displacement b in descending fan-out
    # order. The active bit set forbids occupied slots for every label.
    base=[0]*len(labels)
    occupied=1  # offset zero is reserved for leaves
    taken=0
    for i in sorted(range(1,len(labels)),key=lambda i:-len(labels[i])):
        keys=labels[i]
        forbidden=occupied
        for c,_ in keys:
            if c>=65536: raise ValueError('supplementary-plane surfaces unsupported')
            forbidden |= taken>>c
        b=(forbidden^(forbidden+1)).bit_length()-1
        if b>=1<<24: raise ValueError('transition limit')
        base[i]=b
        occupied |= 1<<b
        for c,_ in keys: taken |= 1<<(b+c)
    def compress(v): return base[v&0xffffff]|(v&0xff000000)
    slots=max(base)+65536
    table=array.array('I',[0])*(2*slots)
    for i,edges in enumerate(labels):
        for c,v in edges:
            j=(base[i]+c)*2
            if table[j+1]: raise ValueError('displacement conflict')
            table[j]=c; table[j+1]=compress(v)
    print(f'{len(words)} surfaces, {len(labels)} minimal states, {sum(map(len,labels))} edges, {slots} slots',file=sys.stderr)
    with open(dest,'wb') as f:
        f.write(pack('<II',0,slots))
        f.write(array.array('I',map(compress,root)).tobytes())
        f.write(table.tobytes())
if __name__=='__main__':
    compile_lex(*sys.argv[1:])
