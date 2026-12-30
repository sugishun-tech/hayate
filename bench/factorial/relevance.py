"""Paired native raw-token retrieval on the JQaRA questions used by the Java pilot."""
from collections import Counter
from functools import lru_cache
import math
import subprocess
from native import excluded


@lru_cache(maxsize=1)
def collection(folder):
    # The upstream reader emits stable hash order, with ascending IDs in each pool.
    pools = []
    selected = set()
    with (folder / 'qrels.tsv').open() as stream:
        for i in range(32):
            batch = []
            for _ in range(100):
                q, doc, label = map(int, next(stream).split())
                if q != i or label not in (0, 1) or (batch and doc <= batch[-1][0]):
                    raise ValueError('Unexpected candidate or judgment order')
                batch.append((doc, label))
                selected.add(doc)
            if not any(value for _, value in batch):
                raise ValueError('No positives')
            pools.append(batch)
    with (folder / 'queries.txt').open('rb') as stream:
        questions = [next(stream) for _ in pools]
    with (folder / 'docs.txt').open('rb') as stream:
        docs = {i: row for i, row in enumerate(stream) if i in selected}
    if len(selected) != 3198 or set(docs) != selected:
        raise ValueError('Expected 3198 passages')
    return list(docs), questions + list(docs.values()), pools


def ndcg(ranking):
    # Sort by descending score, then by ascending global passage ID.
    ordered = sorted(ranking, key=lambda item: (-item[0], item[1]))
    ideal = sum(label for _, _, label in ordered)
    discounts = [1 / math.log2(i+2) for i in range(10)]
    return sum(d * item[2] for d, item in zip(discounts, ordered)) / sum(discounts[:ideal])


def rank(engine, cmd, inputs, cpu):
    ids, rows, pools = collection(inputs)
    flag = '-Owakati' if engine == 'mecab' else '-w'
    output = subprocess.check_output(['taskset', '-c', str(cpu), *cmd, flag], input=b''.join(rows))
    strings = output.decode().split('\n')
    if strings.pop():
        raise ValueError('Incomplete output')
    tokens = []
    for raw, line in zip(rows, strings, strict=True):
        words = line.split()
        if ''.join(words) != ''.join(raw.decode().split()):
            raise ValueError('Native CLI dropped characters')
        tokens.append([w for w in words if not excluded(w)])
    docs = dict(zip(ids, tokens[len(pools):], strict=True))
    freq, length, df = {}, {}, Counter()
    for pid, words in docs.items():
        freq[pid] = Counter(words)
        length[pid] = len(words)
        df.update(set(words))
    mean = sum(length.values()) / len(docs)
    idf = {t: math.log(1 + (len(docs)-n+0.5)/(n+0.5)) for t, n in df.items()}
    out = []
    for query, group in zip(tokens[:len(pools)], pools, strict=True):
        ranking = []
        for pid, label in group:
            norm = 1.2 * (0.25 + 0.75 * length[pid] / mean)
            score = sum(idf[w] * tf / (tf + norm) for w in query if (tf := freq[pid][w]))
            ranking.append((score, pid, label))
        out.append(ndcg(ranking))
    return out
