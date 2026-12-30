"""Paired native CLI measurements on the exact Java benchmark's factorial inputs."""
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory

import fit
import native
import relevance

SRC = Path(__file__).resolve().parents[2]
ENGINES = ('hayate', 'mecab', 'jagger')


def command(tool, engine, folder):
    if engine == 'hayate':
        return [SRC / 'build/hayate', '-M', folder]
    if engine == 'mecab':
        return [tool / fit.ME / 'src/mecab', '-r', '/dev/null', '-d', folder / 'model']
    if engine == 'jagger':
        return [tool / fit.JA / 'src/jagger', '-m', folder]
    raise ValueError(engine)


def fingerprint(engine, folder):
    names = {'mecab': ['model/' + f for f in ('dicrc', 'sys.dic', 'unk.dic', 'matrix.bin', 'char.bin')],
             'hayate': ['tags.bin', 'refine.bin'],
             'jagger': ['patterns.' + f for f in ('da', 'fs', 'cp2i')]}
    return {name: fit.sha(folder / name) for name in names[engine]}


def measure(grid, tool, corpus, size, percent, seed, engine, param, cpu, stage, folder, *, ranking=False):
    import trainh
    root = grid / corpus
    train = root / f'p{percent}-s{seed}/train.jsonl'
    dictionary = grid / f'dict-{size}.csv'
    if engine == 'hayate':
        if size >= 100000:
            import fasttags
            trainh.boundary(grid, size, train, folder, float(param), seed)
            fasttags.tags(grid, SRC, size, train, folder)
        else:
            trainh.fit(grid, SRC, size, train, folder, float(param), seed)
    else:
        getattr(fit, engine)(tool, train, dictionary, folder, param)
    model = fingerprint(engine, folder)
    cmd = command(tool, engine, folder)
    stats = native.evaluate(engine, cmd, root, dictionary, cpu, split=stage,
                            clock=tool/'clock', rounds=3 if stage == 'test' else 0)
    if ranking and stage == 'test':
        stats['ndcg'] = relevance.rank(engine, cmd, grid / 'input', cpu)
    if engine == 'mecab':
        fit.check_loaded(cmd, size)
    return dict(corpus=corpus, size=size, percent=percent, seed=seed, engine=engine, param=str(param),
                stage=stage, cpu=cpu, train=fit.sha(train), dictionary=fit.sha(dictionary), model=model, **stats)


def name(corpus, size, percent, seed, engine, param, stage):
    return f'{corpus}-{size}-{percent}-{seed}-{engine}-{param}-{stage}.json'


def store(results, row):
    filename = name(*(row[k] for k in ('corpus', 'size', 'percent', 'seed', 'engine', 'param', 'stage')))
    target = results / filename
    temp = target.with_suffix('.tmp')
    temp.write_text(json.dumps(row, sort_keys=True) + '\n')
    temp.replace(target)
    print(filename, row['raw']['f1'], row.get('MB_s'), flush=True)


def ranked(size, pct, seed, rank_all):
    return rank_all or (pct == 100 and (size == 100000 or seed == 317))


def run(grid, tool, results, corpus, cpu, sizes, rates, seeds, engines=ENGINES, rank_all=False):
    import trainh
    os.sched_setaffinity(0, {cpu})
    options = {**fit.OPTIONS, 'hayate': tuple(map(str, trainh.COSTS))}
    chosen = {}
    def job(size, pct, seed, eng, param, stage):
        target = results / name(corpus, size, pct, seed, eng, param, stage)
        ranking = stage == 'test' and ranked(size, pct, seed, rank_all)
        prior = None
        if target.exists():
            row = json.loads(target.read_text())
            if row['train'] != fit.sha(grid/corpus/f'p{pct}-s{seed}/train.jsonl') or row['dictionary'] != fit.sha(grid/f'dict-{size}.csv'):
                raise ValueError('Input has changed')
            if not ranking or 'ndcg' in row:
                return row
            prior = row
        with TemporaryDirectory(dir=tool) as folder:
            row = measure(grid, tool, corpus, size, pct, seed, eng, param, cpu, stage, Path(folder), ranking=ranking)
            if prior is not None:
                if any(prior[k] != row[k] for k in ('model', 'raw', 'lemma', 'oov')):
                    raise ValueError('Cannot merge ranking from another model')
                row = dict(prior, ndcg=row['ndcg'])
            store(results, row)
            return row
    for engine in engines:
        candidates = [job(10000, 100, 317, engine, p, 'dev') for p in options[engine]]
        chosen[engine] = max(candidates, key=lambda r: r['raw']['f1'])['param']
    for size in sizes:
        for seed in seeds:
            for pct in rates:
                offset = (seed + list(rates).index(pct)) % len(engines)
                for engine in engines[offset:] + engines[:offset]:
                    job(size, pct, seed, engine, chosen[engine], 'test')
