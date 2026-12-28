#!/usr/bin/env python3
"""Paired CLI benchmarks. All data and tools must already be present locally."""
import argparse
from collections import Counter, namedtuple
import csv
from functools import lru_cache
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import random
import shutil
from statistics import median
import subprocess
import sys
import tempfile
import time


Token = namedtuple("Token", "surface pos lemma reading ctype cform")
KANA = str.maketrans({n: n - 0x60 for n in range(0x30a1, 0x30f7)})
SEED = 20261228
FIELDS = ("boundary", "word", "pos", "lemma", "reading", "inflection", "joint",
          "reading_raw", "active_inflection")
# Counts kept for paired document bootstraps.
TARGETS = ("boundary", "word", "pos", "joint")
LOCAL = ("gold", "gold_holdout", "practical")
TESTS = Path(os.path.relpath(Path(__file__).resolve().parents[2] / "tests"))
IPADIC = ("mecab", "full", "exact", "fast", "old", "old-fast")
MECAB = ("mecab", "mecab-juman")


@lru_cache(maxsize=1)
def examples(dataset):
    # Use the same UTF-8 span and whitespace rules as tests/accuracy.py.
    spec = importlib.util.spec_from_file_location("local_accuracy", TESTS/"accuracy.py")
    local = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(local)
    path = TESTS/(dataset + ".tsv")
    if dataset == "practical":
        # These are segmentation references only. Keep mixed-script surface
        # spelling and offsets, including any whitespace between tokens.
        rows = []
        for line in path.read_text(encoding="utf8").splitlines():
            if not line or line.startswith("#"):
                continue
            genre, text, spec = line.split("\t")
            spans = local.index_tokens(text, (dict(surface=w) for w in spec.split()))
            rows.append((genre, text, spans))
        return local, rows
    return local, list(local.dataset(path))


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


def fingerprints(paths):
    result = {}
    for path in sorted(set(paths)):
        h = hashlib.sha256()
        with path.open("rb") as f:
            for block in iter(lambda: f.read(1024*1024), b""):
                h.update(block)
        result[str(path)] = dict(bytes=path.stat().st_size, sha256=h.hexdigest())
    return result


def lines(raw):
    if not raw or raw[-1] != 10:
        raise ValueError("Expected LF-terminated input or output")
    return raw.decode("utf8")[:-1].split("\n")


def decode_full(raw, engine):
    tokens = []
    docs = []
    for line in lines(raw):
        if line == "EOS":
            docs.append(tokens)
            tokens = []
            continue
        if engine == "jagger":
            w, features = line.split("\t", 1)
            pos, _, ct, cf, lemma, rd, _ = features.split(",", 6)
        elif engine in MECAB:
            w, features = line.split("\t", 1)
            cols = next(csv.reader([features], strict=True))
            if engine == "mecab-juman":
                pos, _, ct, cf, lemma, rd, _ = cols
            else:
                # IPADIC omits reading and pronunciation for unknown words.
                if len(cols) == 7:
                    cols += ["*", "*"]
                pos, _, _, _, ct, cf, lemma, rd, _ = cols
        else:
            w, lemma, pos, rd, ct, cf, unknown = line.split("\t")
            if unknown not in ("0", "1"):
                raise ValueError("Unexpected unknown flag")
        if not all((w,pos,ct,cf,lemma,rd)):
            raise ValueError("Empty token or field")
        tokens.append(Token(w, pos, w if lemma == "*" else lemma, rd, ct, cf))
    if tokens:
        raise ValueError("Missing EOS")
    return docs


def nonspace(s):
    return "".join(s.split())


def inspect(raw, fmt, engine, source):
    if fmt == "full":
        data = decode_full(raw, engine)
        segs = [[t.surface for t in row] for row in data]
    else:
        data = None
        segs = [row.split() for row in lines(raw)]
    if len(source) != len(segs):
        raise ValueError(f"Expected {len(source)} sentences, got {len(segs)}")
    white = 0
    for i, (s, words) in enumerate(zip(source, segs)):
        joined = "".join(words)
        if s != joined:
            if nonspace(s) != nonspace(joined) or (nonspace(s) == s):
                raise ValueError(f"Surface mismatch at line {i+1}")
            white += 1
    n = sum(map(len,segs))
    info = dict(output_bytes=len(raw), output_sha256=sha(raw), sentences=len(segs),
                tokens=n, whitespace_only_tokens=sum(x.isspace() for row in segs for x in row),
                lines_differing_only_in_whitespace=white, nonspace_preserved=True)
    return data, [[nonspace(w) for w in row if nonspace(w)] for row in segs], info


def intervals(words):
    out = {}
    start = 0
    for t in words:
        end = start + len(t.surface)
        out[(start,end)] = t
        start = end
    return out


def counts(ref, pred, tags=True):
    gi, pi = intervals(ref), intervals(pred)
    gb = {i for i, _ in gi if i > 0}
    pb = {i for i, _ in pi if i > 0}
    tp = Counter(boundary=len(gb & pb), word=len(gi.keys() & pi.keys()))
    if not tags:
        return dict(boundary=(tp["boundary"],len(pb),len(gb)),
                    word=(tp["word"],len(pi),len(gi)))
    for span in gi.keys() & pi.keys():
        x, y = gi[span], pi[span]
        pos, lemma = x.pos == y.pos, x.lemma == y.lemma
        reading = x.reading.translate(KANA) == y.reading.translate(KANA)
        conj = (x.ctype,x.cform) == (y.ctype,y.cform)
        tp["pos"] += pos
        tp["lemma"] += lemma
        tp["reading"] += reading
        tp["reading_raw"] += x.reading == y.reading
        tp["inflection"] += conj
        tp["active_inflection"] += conj and (x.ctype,x.cform) != ("*","*")
        tp["joint"] += pos and lemma and reading and conj
    result = {k: (tp[k],len(pi),len(gi)) for k in FIELDS}
    result["boundary"] = (tp["boundary"],len(pb),len(gb))
    result["active_inflection"] = (tp["active_inflection"],
        sum((t.ctype,t.cform) != ("*","*") for t in pred),
        sum((t.ctype,t.cform) != ("*","*") for t in ref))
    return result


def metrics(t,p,g):
    return dict(tp=t,pred=p,gold=g,precision=t/p if p else float(not g),
                recall=t/g if g else float(not p),f1=2*t/(p+g) if p+g else 1.0)


def report(rows):
    if not rows:
        raise ValueError("Nothing to score")
    result = {k: metrics(*(sum(x) for x in zip(*(r[k] for r in rows)))) for k in rows[0]}
    for k in ("word","joint"):
        if k not in result:
            continue
        hits = sum(t == p == g for t,p,g in (r[k] for r in rows))
        result[k + "_sentence"] = dict(correct=hits,total=len(rows),accuracy=hits/len(rows))
    return result


def doc_groups(root, split, source):
    """Restore document IDs only if the original and converted orders agree."""
    corpus = root / "KWDLC"
    ids = set((corpus/"id/split_for_pas"/(split+".id")).read_text(encoding="utf8").splitlines())
    groups = []
    reconstructed = []
    for path in sorted((corpus/"knp").glob("*/*.knp")):
        if path.stem not in ids:
            continue
        start = len(reconstructed)
        words = []
        for row in path.read_text(encoding="utf8").splitlines():
            if row == "EOS":
                reconstructed.append("".join(words))
                words.clear()
            elif row and row[0] not in "#*+@":
                words.append(row.split(" ",1)[0])
        groups.append((start,len(reconstructed)))
    if len(groups) != len(ids) or reconstructed != source:
        raise ValueError("Cannot verify KWDLC document order")
    return groups


def paired(rows, groups, repeats):
    """Micro F1 difference, candidate minus first engine, paired by source document."""
    if len(rows) < 2 or not repeats:
        return {}
    names = list(rows)
    def collapse(data):
        return {k:[(sum(r[k][0] for r in data[a:b]),sum(r[k][1]+r[k][2] for r in data[a:b]))
                   for a,b in groups] for k in TARGETS if k in data[0]}
    def value(ar, sample):
        t = n = 0
        for i in sample:
            x,y = ar[i]
            t += x
            n += y
        return 2*t/n if n else 1.0
    blocks = {name:collapse(data) for name,data in rows.items()}
    n = len(groups)
    def differences(sample):
        scores = {name:{k:value(x,sample) for k,x in b.items()} for name,b in blocks.items()}
        ref = scores[names[0]]
        return {name:{k:s-ref[k] for k,s in scores[name].items() if k in ref} for name in names[1:]}
    obs = differences(range(n))
    rng = random.Random(SEED)
    samples = [differences(rng.choices(range(n),k=n)) for _ in range(repeats)]
    result = {}
    for name in names[1:]:
        result[name] = {}
        for k,delta in obs[name].items():
            vals = sorted(s[name][k] for s in samples)
            result[name][k] = dict(delta=delta,
                percentile_95=[vals[int((repeats-1)*.025)],vals[int((repeats-1)*.975)]])
    return dict(reference=names[0],seed=SEED,replicates=repeats,documents=n,differences=result)


def checked_output(commands, sample, src):
    diagnostics, parsed, reference = {}, {}, {}
    for (name,fmt), cmd in commands.items():
        data = subprocess.check_output(cmd,input=sample)
        parsed[name,fmt], rows, info = inspect(data,fmt,name,src)
        if name in reference and reference[name] != rows:
            raise ValueError(f"{name}: -w and full segmentations differ")
        reference[name] = rows
        diagnostics[name+"/"+fmt] = dict(argv=cmd,**info)
    return diagnostics,parsed


def local_accuracy(a, sample, commands):
    local, corpus = examples(a.dataset)
    diag, parsed = checked_output(commands,sample,lines(sample))
    scores = {}
    for name in a.engines:
        rows = []
        for (_,text,gold),words in zip(corpus,parsed[name,"full"]):
            pred = local.index_tokens(text, (dict(surface=t.surface) for t in words))
            c = local.score(text,gold,pred,known=set(),tags=False)
            rows.append(dict(boundary=(c["matched_boundaries"],c["predicted_boundaries"],c["gold_boundaries"]),
                             word=(c["matched_tokens"],c["predicted_tokens"],c["gold_tokens"])))
        scores[name] = rows
    result = dict(outputs=diag,all={name:report(rows) for name,rows in scores.items()})
    if a.bootstrap:
        result["paired"] = paired(scores,[(i,i+1) for i in range(len(corpus))],a.bootstrap)
    return result


def accuracy(a, sample, commands, model):
    if a.dataset in LOCAL:
        return local_accuracy(a,sample,commands)
    source = lines(sample)
    if any(c.isspace() for s in source for c in s):
        raise ValueError("KWDLC scoring requires space-free sentences")
    raw = (model/(a.dataset+".JAG")).read_bytes()
    gold,_,_ = inspect(raw,"full","jagger",source)
    diag, parsed = checked_output(commands,sample,source)
    scores = {name:[counts(g,p,tags=name not in IPADIC) for g,p in zip(gold,parsed[name,"full"])]
              for name in a.engines}
    seen = set(lines((model/"train").read_bytes()))
    fresh = []
    distinct = set()
    overlap = 0
    for i,text in enumerate(source):
        if text in seen:
            overlap += 1
        elif text not in distinct:
            distinct.add(text)
            fresh.append(i)
    vocab = {line.partition("\t")[0] for line in lines((model/"train.JAG").read_bytes()) if line!="EOS"}
    by_vocab = {}
    for name in a.engines:
        strata = {}
        for is_oov in (False,True):
            sub = []
            for g,p in zip(gold,parsed[name,"full"]):
                gi,pi=intervals(g),intervals(p)
                selected = {span:t for span,t in gi.items() if (t.surface not in vocab)==is_oov}
                total=len(selected)
                span_ok=joint_ok=pos_ok=read_ok=0
                for span,t in selected.items():
                    if span in pi:
                        span_ok += 1
                        if name not in IPADIC:
                            flags=counts([t],[pi[span]])
                            joint_ok += flags["joint"][0]
                            pos_ok += flags["pos"][0]
                            read_ok += flags["reading"][0]
                sub.append((total,span_ok,pos_ok,read_ok,joint_ok))
            total,sw,sp,sr,sj=map(sum,zip(*sub))
            item = dict(gold=total, word_tp=sw, word_recall=sw/total if total else None)
            if name not in IPADIC:
                item.update(pos_tp=sp, reading_tp=sr, joint_tp=sj, joint_recall=sj/total if total else None)
            strata["absent" if is_oov else "present"] = item
        by_vocab[name]=strata
    result = dict(annotation_sha256=sha(raw),outputs=diag,by_train_surface=by_vocab,
                  all={name:report(rows) for name,rows in scores.items()},
                  overlap_train_sentences=overlap,unseen_unique_sentences=len(fresh),
                  unseen_unique={name:report([rows[i] for i in fresh]) for name,rows in scores.items()})
    if a.bootstrap:
        result["paired"] = paired(scores,doc_groups(a.root,a.dataset,source),a.bootstrap)
    return result


def summary(values):
    m = median(values)
    return dict(median=m,mad=median([abs(v-m) for v in values]),min=min(values),max=max(values))


def speed(a, sample, commands):
    source = lines(sample)
    diag,_ = checked_output(commands,sample,source)
    n = len(sample)
    copies = max(1,(a.mib*1048576+n-1)//n)
    total = n*copies
    seconds = {label:[] for label in diag}
    order = []
    with tempfile.TemporaryFile() as inp, open(os.devnull,"wb") as sink:
        for _ in range(copies):
            inp.write(sample)
        inp.flush()
        for i in range(-1,a.rounds):
            names = list(a.engines)
            shift = max(0,i)%len(names)
            names = names[shift:]+names[:shift]
            if i>=0 and (i//len(names))%2:
                names.reverse()
            fmts = list(a.formats)
            if i>=0 and i%2:
                fmts.reverse()
            schedule = [(name,fmt) for fmt in fmts for name in names]
            if i>=0:
                order.append([name+"/"+fmt for name,fmt in schedule])
            for name,fmt in schedule:
                inp.seek(0)
                start = time.perf_counter_ns()
                subprocess.run(commands[name,fmt],stdin=inp,stdout=sink,check=True)
                elapsed = (time.perf_counter_ns()-start)*1e-9
                if inp.tell()!=total:
                    raise ValueError(f"{name} failed to read the input")
                if i>=0:
                    seconds[name+"/"+fmt].append(elapsed)
    ratios = {}
    for label,values in seconds.items():
        stats = summary([total/(x*1e6) for x in values])
        r = diag[label]
        scale = stats["median"]*1e6/n
        r.update(seconds=values,MB_s=stats,GB_s=stats["median"]/1000,
                 sentences_s=scale*len(source),chars_s=scale*sum(map(len,source)),tokens_s=scale*r["tokens"])
        name,fmt = label.split("/")
        if name != a.engines[0]:
            ref = seconds[a.engines[0]+"/"+fmt]
            ratios[label] = summary([t0/t for t0,t in zip(ref,values)])
    return dict(copies=copies,bytes_per_trial=total,warmups_per_condition=1,
                rounds=a.rounds,order=order,results=diag,ratio_reference=a.engines[0],
                paired_speed_ratios=ratios)


def setup(a):
    model = a.root/"model/kwdlc"
    table = {}
    files = []
    for engine in a.engines:
        if engine=="jagger":
            exe=a.root/"src/jagger"
            files += [exe,model/"patterns.cp2i",model/"patterns.fs",model/"patterns.da"]
            cmd=[str(exe),"-m",str(model)]
        elif engine in MECAB:
            exe = shutil.which(a.mecab)
            if not exe:
                raise FileNotFoundError(f"Cannot find MeCab executable: {a.mecab}")
            dic = a.mecab_dic if engine=="mecab" else a.mecab_juman
            files.append(Path(exe))
            files.extend(dic/n for n in ("dicrc","sys.dic","char.bin","unk.dic","matrix.bin"))
            cmd=[exe,"-r",os.devnull,"-d",str(dic)]
        elif engine in ("old","old-fast"):
            files += [a.old,a.old_dict]
            cmd=[str(a.old),"-d",str(a.old_dict),"-m","exact" if engine=="old" else "fast"]
        elif engine in IPADIC:
            files += [a.new, a.dictionary]
            cmd=[str(a.new),"-d",str(a.dictionary),"-m",engine]
        else:
            files += [a.new,*a.model_file]
            directory = Path(os.getenv("HAYATE_MODELS","models"))
            if not a.model_file:
                segmenter = "refine" if engine=="practical" else engine
                files.append(directory/(segmenter+".bin"))
                if "full" in a.formats or engine=="practical":
                    files.append(directory/"tags.bin")
            cmd=[str(a.new),"-M",str(directory),"-m",engine]
        wakati = "-Owakati" if engine in MECAB else "-w"
        for fmt in a.formats:
            table[engine,fmt]=["taskset","-c",str(a.cpu),*cmd]+([wakati] if fmt=="wakati" else [])
    if a.dataset in ("dev","test"):
        chunk=[model/a.dataset]
    elif a.dataset in LOCAL:
        chunk=[TESTS/(a.dataset+".tsv")]
        files += [*chunk,TESTS/"accuracy.py"]
        _, corpus = examples(a.dataset)
        sample = "".join(text+"\n" for _,text,_ in corpus).encode()
        return model,table,files,chunk,sample
    elif a.dataset=="mixed9":
        chunk=sorted(Path("bench/data").glob("*.txt"))
    else:
        chunk=[Path("bench/data",a.dataset+".txt")]
    raw=[p.read_bytes() for p in chunk]
    if not raw or not all(b.endswith(b"\n") for b in raw):
        raise ValueError("Expected nonempty LF-terminated corpora")
    return model,table,files,chunk,b"".join(raw)


def parse():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--task",choices=("accuracy","speed"),default="accuracy")
    p.add_argument("--dataset",default="dev",choices=["dev","test","mixed9",*LOCAL]+
                   sorted(f.stem for f in Path("bench/data").glob("*.txt")))
    p.add_argument("--engines",default="jagger,old,swift,refine",
                   help="comma separated, first engine is the reference")
    p.add_argument("--format",default="both",choices=("both","wakati","full"))
    p.add_argument("--rounds",type=int,default=5)
    p.add_argument("--bootstrap",type=int,default=2000)
    p.add_argument("--mib",type=int,default=4)
    p.add_argument("--cpu",type=int,default=2)
    p.add_argument("--root",type=Path,default=Path(os.getenv("JAGGER_ROOT","../research/jagger-2026-12-03")))
    p.add_argument("--mecab",default=os.getenv("MECAB_BIN","mecab"))
    p.add_argument("--mecab-dic",type=Path,default=os.getenv("MECAB_DIC"),help="UTF-8 IPADIC directory")
    p.add_argument("--mecab-juman",type=Path,default=os.getenv("MECAB_JUMAN"),help="UTF-8 JUMAN dictionary directory")
    p.add_argument("--dictionary",type=Path,default=os.getenv("HAYATE_DICT","build/hayate.hyd"))
    p.add_argument("--old",type=Path,default=Path("../initial/hayate"))
    p.add_argument("--old-dict",type=Path,default=Path("build/hayate.hyd"))
    p.add_argument("--new",type=Path,default=Path("build/hayate"))
    p.add_argument("--model-file",type=Path,action="append",default=[],
                   help="new model files to fingerprint instead of automatic detection (repeatable)")
    a=p.parse_args()
    a.engines=a.engines.split(",")
    if not all(n and n.replace("-","").replace("_","").isalnum() for n in a.engines):
        p.error("invalid engine name")
    if len(a.engines)!=len(set(a.engines)):
        p.error("duplicate engine")
    if "mecab" in a.engines and not a.mecab_dic:
        p.error("mecab requires --mecab-dic or MECAB_DIC")
    if "mecab-juman" in a.engines and not a.mecab_juman:
        p.error("mecab-juman requires --mecab-juman or MECAB_JUMAN")
    if a.task=="accuracy" and (a.dataset not in ("dev","test",*LOCAL) or a.format!="both"):
        p.error("accuracy requires dev/test/gold/gold_holdout/practical with --format both")
    if min(a.rounds,a.mib)<1 or a.bootstrap<0:
        p.error("invalid rounds/mib/bootstrap")
    if a.cpu not in os.sched_getaffinity(0):
        p.error("choose an available logical CPU")
    a.formats=("wakati","full") if a.format=="both" else (a.format,)
    return a


def main():
    a=parse()
    model,commands,paths,source,raw=setup(a)
    if a.task=="accuracy" and a.dataset not in LOCAL:
        paths += [model/"train",model/"train.JAG",model/(a.dataset+".JAG")]
    pre=fingerprints(paths)
    context=dict(harness_sha256=sha(Path(__file__).read_bytes()),task=a.task,dataset=a.dataset,cpu=a.cpu,engines=a.engines,
        input_files=list(map(str,source)),sample_bytes=len(raw),sample_sha256=sha(raw),
        sentences=raw.count(b"\n"),chars=len(raw.decode())-raw.count(b"\n"),files=pre)
    if a.task=="speed":
        context.update(speed(a,raw,commands))
    else:
        context.update(accuracy(a,raw,commands,model))
    if fingerprints(paths)!=pre:
        sys.exit("An executable or model changed during this measurement")
    print(json.dumps(context,ensure_ascii=False,indent=2))


if __name__ == "__main__":
    main()
