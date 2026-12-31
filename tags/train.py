#!/usr/bin/env python3
"""Offline compiler for dictionary entries plus local context decisions."""
import argparse
import math
from collections import Counter, defaultdict
import os
from pathlib import Path
import struct
import sys
import tempfile

def trace(*msg):
    print(*msg, file=sys.stderr, flush=True)

def corpus(path):
    tokens = []
    with path.open(encoding="utf-8-sig") as f:
        for row in f:
            if row.rstrip() == "EOS":
                if tokens:
                    yield tokens
                tokens = []
                continue
            word, rest = row.rstrip("\n").split("\t", 1)
            tag = tuple(rest.split(",", 6)[:6])
            if len(tag) != 6 or not word or "\0" in row:
                raise ValueError("invalid annotation")
            tokens.append((word, tag))
    if tokens:
        raise ValueError("missing EOS")

def numeral(x):
    # Japanese cardinals under 10,000. The context model can still override
    # a reading for counters. Zero-padding and longer strings are not expanded.
    d=['ぜろ','いち','に','さん','よん','ご','ろく','なな','はち','きゅう']
    if x==0: return d[0]
    special={300:'さんびゃく',600:'ろっぴゃく',800:'はっぴゃく',
             3000:'さんぜん',8000:'はっせん'}
    y=''
    for power,u in [(1000,'せん'),(100,'ひゃく'),(10,'じゅう'),(1,'')]:
        v=(x//power)%10
        if v: y+=special.get(v*power,('' if v==1 and power>1 else d[v])+u)
    return y

KANA=str.maketrans({c:c-96 for c in range(0x30a1,0x30f7)})
LETTERS=['えー','びー','しー','でぃー','いー','えふ','じー','えいち','あい','じぇー',
         'けー','える','えむ','えぬ','おー','ぴー','きゅー','あーる','えす','てぃー',
         'ゆー','ぶい','だぶりゅー','えっくす','わい','ぜっと']
def normalize_yomi(word,reading):
    if reading==word and 1<=len(word)<=4 and all('Ａ'<=ch<='Ｚ' for ch in word):
        return ''.join(LETTERS[ord(ch)-ord('Ａ')] for ch in word)
    return reading.translate(KANA)

def read_dictionary(path):
    best = {}
    stems = {}
    with path.open(encoding="utf-8-sig") as f:
        for row in f:
            word, _, _, cost, p, sub, ct, cf, lemma, yomi, _ = row.rstrip("\n").split(",", 10)
            if not word or "\0" in row:
                raise ValueError("invalid dictionary entry")
            w = int(cost)
            if (p,cf) in (('動詞','基本連用形'),('形容詞','語幹')):
                if word not in stems or w<stems[word][0]:
                    stems[word]=(w,(p,sub,ct,cf,lemma,normalize_yomi(word,yomi)))

            # Stems in JUMAN overlap numerous independent words. Prefer
            # inflected/canonical forms unless the corpus supplies evidence.
            if cf in ("語幹","未然形","タ接連用形"): w += 3500
            if sub in ("人名","地名","組織名"): w += 1300
            if word not in best or w < best[word][0]:
                best[word] = (w,(p,sub,ct,cf,lemma,normalize_yomi(word,yomi)))
    vocab={s: row[1] for s,row in best.items()}
    for x in range(10000):
        narrow=str(x)
        wide=''.join(chr(ord(c)+0xfee0) for c in narrow)
        y=numeral(x)
        for key in (narrow,wide): vocab.setdefault(key,('名詞','数詞','*','*',key,y))
    return vocab,{s:v[1] for s,v in stems.items()}

def same(a,b):
    # Relative importance of coarse POS, fine POS, conjugation, lemma and yomi.
    if a[:1] != b[:1]: return 0
    if a[:2] != b[:2]: return 0.43
    if a[:4] != b[:4]: return 0.62
    if a[:5] != b[:5]: return 0.86
    return 1.0 if a==b else 0.91

def vote(counts):
    if len(counts)==1: return next(iter(counts))
    return max(counts,key=lambda a:sum(same(a,b)*n for b,n in counts.items()))

def grow(rows,depth,threshold,emit,leaf):
    total=Counter(y for x,y in rows)
    n=len(rows)
    if len(total)==1 or depth==0 or n<3:
        return leaf(vote(total))
    # Reduction of the sum of squared residuals for the one-hot responses.
    baseline=sum(q*q for q in total.values())/n
    best=threshold
    split=None
    for col in range(len(rows[0][0])):
        hist={}
        for features,y in rows:
            key=features[col]
            if key not in hist: hist[key]={}
            c=hist[key]
            c[y]=c.get(y,0)+1
        for key,c in hist.items():
            m=sum(c.values())
            if m==n: continue
            # Penalize singleton lexical rules more than grammatical classes.
            if col>=8 and m<2: continue
            a=sum(q*q for q in c.values())
            b=sum(q*c[k] for k,q in total.items() if k in c)
            score=a/m + (baseline*n - 2*b + a)/(n-m)-baseline
            if score>best+1e-8:
                split=col,key
                best=score
    if split is None: return leaf(vote(total))
    col,key=split
    left,right=[],[]
    for row in rows:
        (left if row[0][col]==key else right).append(row)
    yes=grow(left,depth-1,threshold,emit,leaf)
    no=grow(right,depth-1,threshold,emit,leaf)
    if yes==no: return yes
    return emit(col,key,yes,no)

def hashword(b):
    # Shared, length-aware mapping for the two lookup tables.
    z=len(b)
    if z<=8: x=int.from_bytes(b,'little')
    else: x=int.from_bytes(b[:8],'little')^(int.from_bytes(b[-8:],'little')*0x9e3779b97f4a7c15)
    return (((x ^ (z<<52))*0x9e3779b97f4a7c15)>>32)&0xffffffff

def compile_model(args):
    train=list(corpus(args.train))
    vocab,stems=read_dictionary(args.dict)
    counts=defaultdict(Counter)
    for doc in train:
        for s,t in doc:
            if s in vocab: counts[s][t]+=1
    frequencies=Counter({s:sum(c.values()) for s,c in counts.items()})
    trace('train docs',len(train),'dictionary surfaces',len(vocab),'seen',len(counts))
    keys=list(frequencies)
    keys.sort(key=lambda s:-frequencies[s])
    default={s:vote(c) for s,c in counts.items()}
    def stem_group(s):
        t=default.get(s,vocab[s])
        return (t[0],t[3])==(stems[s][0],stems[s][3]) or t[:2]==('名詞','普通名詞')
    shared={s for s in stems if frequencies[s]<4 and stem_group(s) and args.depth}
    indexed=set(keys)|shared
    keys.extend(s for s in vocab if s in shared and s not in counts)
    keys.extend(s for s in vocab if s not in indexed)
    ids={s:i+3 for i,s in enumerate(keys)}
    unknown=('名詞','普通名詞','*','*','*','*')
    num=('名詞','数詞','*','*','*','*')
    def wordid(s):
        return ids.get(s,2 if s.isdecimal() else 1)
    def base(s):
        return default.get(s,vocab.get(s,num if s.isdecimal() else unknown))
    labels={}
    def parts(t):
        if t is None: return (0,0,0,0)
        # One namespace per tag component.
        values=(t[0],t[:2],t[3],t[:4])
        return tuple(labels.setdefault(v,len(labels)+1) for v in values)
    examples=defaultdict(list)
    contexts=defaultdict(list)
    for doc in train:
        for i,(s,t) in enumerate(doc):
            ambiguous=s in counts and len(counts[s])>1
            if not ambiguous and s not in stems: continue
            left=doc[i-1] if i else None
            right=doc[i+1] if i+1<len(doc) else None
            lp=parts(left[1]) if left else parts(None)
            rp=parts(base(right[0])) if right else parts(None)
            li=wordid(left[0]) if left else 0
            ri=wordid(right[0]) if right else 0
            ll=wordid(doc[i-2][0]) if i>=2 else 0
            rr=wordid(doc[i+2][0]) if i+2<len(doc) else 0
            x=lp+rp+(li,ri,ll,rr)
            if ambiguous: examples[s].append((x,t))
            if s in stems:
                stem=stems[s]
                if (t[0],t[3])==(stem[0],stem[3]) or t[:2]==('名詞','普通名詞'):
                    contexts[stem[0]].append((x,(t[0],)*6))
    # Share syntactic evidence between rare continuative forms and adjective
    # stems which may function as nouns. The word-specific leaves retain
    # individual dictionary readings and lemmas.
    templates={k:grow(v,5,8.0,lambda *q:q,lambda t:t[0]) for k,v in contexts.items()}
    def specialize(node,emit,leaf):
        if isinstance(node,str): return leaf(node)
        c,key,yes,no=node
        return emit(c,key,specialize(yes,emit,leaf),specialize(no,emit,leaf))
    trace('ambiguous',len(examples))
    pool=bytearray(b'*\0')
    offsets={'*':0}
    def string(v):
        if v not in offsets:
            offsets[v]=len(pool)
            pool.extend(v.encode()+b'\0')
        return offsets[v]
    groups={}
    groupbuf=bytearray()
    def addgroup(t):
        if t[:4] not in groups:
            groups[t[:4]]=len(groups)
            groupbuf.extend(struct.pack('<8I',*map(string,t[:4]),*parts(t)))
        return groups[t[:4]]
    # IDs 0..2 are the sentence limit, unknown and decimal references.
    record=struct.Struct('<5I')
    features=bytearray((len(keys)+3)*record.size)
    # Only frequent dictionary surfaces and context alternatives merit a
    # formatted row. Avoid paying this space for the entire cold lexicon.
    first_cold=len(indexed)+3
    lines=bytearray(first_cold*8)
    def put(i,s,t,tree):
        off=string(s)
        record.pack_into(features,i*record.size,tree,addgroup(t),off,string(t[4]),string(t[5]))
        if (i<first_cold and i>=3) or i>=len(keys)+3:
            line_id=i if i<first_cold else first_cold+i-(len(keys)+3)
            if 8*line_id==len(lines): lines.extend(b'\0'*8)
            if t[4]!='*':
                value='\t'+'\t'.join((t[4],t[0],t[5],t[2],t[3]))+'\t0\n'
                encoded=value.encode()
                struct.pack_into('<II',lines,8*line_id,len(pool),len(encoded))
                pool.extend(encoded+b'\0')
    put(0,'*',unknown,0)
    put(1,'*',unknown,0)
    put(2,'*',num,0)
    trees=bytearray(b'\0'*16)
    def emit(col,key,a,b):
        i=len(trees)//16
        trees.extend(struct.pack('<4I',col,key,a,b))
        return 0x80000000|i
    direct=bytearray(65536*4)
    freqcount=sum(not (len(s)==1 and len(s.encode())==3) for s in indexed)
    coldcount=sum(not (len(s)==1 and len(s.encode())==3) for s in keys)-freqcount
    hot=bytearray(8*(1<<(max(2,2*freqcount)-1).bit_length()))
    cold=bytearray(8*(1<<(max(2,int(1.4*coldcount))-1).bit_length()))
    bucket=struct.Struct('<2I')
    for i,s in enumerate(keys,3):
        tag=base(s)
        tree=0
        if (s in examples or s in shared) and args.depth:
            assigned={tag:i}
            def leaf(t):
                if t not in assigned:
                    assigned[t]=len(features)//record.size
                    features.extend(b'\0'*record.size)
                    put(assigned[t],s,t,0)
                return assigned[t]
            if s in shared and stems[s][0] in templates:
                stem=stems[s]
                form=stem if tag[0]=='名詞' else tag
                noun=tag if tag[0]=='名詞' else ('名詞','普通名詞','*','*',s,tag[5])
                rule=specialize(templates[stem[0]],emit,lambda y:leaf(noun if y=='名詞' else form))
            elif s in examples:
                rule=grow(examples[s],args.depth,args.gain,emit,leaf)
            else: rule=i
            if rule&0x80000000: tree=rule
        put(i,s,tag,tree)
        b=s.encode()
        if len(b)==3 and 0xe0<=b[0]<=0xef:
            struct.pack_into('<I',direct,ord(s)*4,i)
        else:
            table=hot if s in indexed else cold
            mask=len(table)//8-1
            h=hashword(b)
            j=h&mask
            while bucket.unpack_from(table,j*8)[1]: j=(j+1)&mask
            bucket.pack_into(table,j*8,h,i)
    info=(len(features)//record.size,len(groups),len(trees)//16,len(hot)//8,len(cold)//8,
          len(pool),len(keys)+3,first_cold)
    trace('records, groups, tree nodes, hot, cold, bytes, base, first cold',info)
    header=struct.pack('<8s8I',b'HTAG0001',*info)
    args.out.parent.mkdir(parents=True,exist_ok=True)
    tmp=tempfile.NamedTemporaryFile(dir=args.out.parent,delete=False)
    try:
        with tmp:
            for b in (header,direct,hot,cold,features,groupbuf,trees,lines,pool): tmp.write(b)
        os.chmod(tmp.name,0o644)
        os.replace(tmp.name,args.out)
    finally: Path(tmp.name).unlink(missing_ok=True)
    trace('model bytes',args.out.stat().st_size)

if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('dict',type=Path)
    ap.add_argument('train',type=Path)
    ap.add_argument('out',type=Path)
    ap.add_argument('--depth',type=int,default=16)
    ap.add_argument('--gain',type=float,default=0.9)
    args=ap.parse_args()
    if args.depth < 0:
        ap.error("--depth must be non-negative")
    if not math.isfinite(args.gain) or args.gain < 0:
        ap.error("--gain must be finite and non-negative")
    compile_model(args)
