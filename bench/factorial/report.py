"""Rebuild the native report from numbers alone; reject missing or unpaired trials."""
from collections import defaultdict
import csv
import json
import math
from pathlib import Path
import random
from statistics import mean, median
import sys

ENGINES = ('hayate', 'mecab', 'jagger')
PARAMS = {'hayate': ('0.018', '0.18'), 'mecab': ('0.1', '1.0'), 'jagger': ('full', 'coarse')}
NAMES = {'kwdlc': 'KWDLC', 'gsd': 'UD Japanese GSD', 'kyoto': '京都大学テキストコーパス'}


def collect(rows, dest):
    with (dest / 'native.jsonl').open('wb') as out:
        for file in sorted(rows.glob('*.json')):
            out.write(file.read_bytes())


def require(condition, message):
    if not condition:
        raise ValueError(message)


def validate(rows, metadata):
    calibration, test, gold, cpu = {}, defaultdict(dict), {}, {}
    for row in rows:
        c, n, p, seed, e, param, stage = (row[k] for k in
                ('corpus', 'size', 'percent', 'seed', 'engine', 'param', 'stage'))
        source = metadata['corpora'][c]
        require(param in PARAMS[e] and stage in ('dev','test'), 'Unexpected run configuration')
        require(metadata['dictionaries'][str(n)] == row['dictionary'], 'Dictionary mismatch')
        require(source['subsets'][f'p{p}-s{seed}']['sha256'] == row['train'], 'Subset mismatch')
        require(cpu.setdefault((c,n), row['cpu']) == row['cpu'] and row['cpu'] in metadata['logical_cpus'],
                'Changed CPU affinity')
        for field in ('raw', 'lemma', 'oov'):
            values = row[field]
            g, pred, hit = (values[k] for k in ('gold', 'pred', 'tp'))
            require(gold.setdefault((c, n, stage, field), g) == g, 'Unpaired reference counts')
            require(0 <= hit <= min(g, pred) and values['f1'] == 2*hit/(g+pred), 'Incorrect F1')
            require(hit <= row['raw']['tp'] and g <= row['raw']['gold'] and pred <= row['raw']['pred'],
                    'OOV or lemma counts exceed raw counts')
        if stage == 'dev':
            require((n,p,seed) == (10000,100,317) and (c,e,param) not in calibration, 'Invalid dev grid')
            calibration[c,e,param] = row['raw']['f1']
            continue
        size = source['split']['splits']['test']
        single = size['utf8_bytes'] + size['sentences']
        require(row['bytes'] == single * math.ceil(1048576 / single), 'Unequal speed input')
        times, rss = row['wall_ns'], row['maxrss_kib']
        require(len(times) == len(rss) == 3 and min(times + rss) > 0, 'Incomplete samples')
        require(row['rss_kib'] == median(rss) and
                row['MB_s'] == median(row['bytes'] * 1000/t for t in times), 'Bad median')
        if 'ndcg' in row:
            require(len(row['ndcg']) == 32 and all(0 <= x <= 1 for x in row['ndcg']), 'Invalid nDCG')
        block = test[c,n,p,seed]
        require(e not in block, 'Duplicate measurement')
        block[e] = row
    winners = {}
    for c in metadata['corpora']:
        for e in ENGINES:
            require(all((c,e,k) in calibration for k in PARAMS[e]), 'Missing calibration point')
            winners[c,e] = max(PARAMS[e], key=lambda k: calibration[c,e,k])
    require(test and {k[0] for k in test} == set(metadata['corpora']), 'Missing test corpus')
    for (c, n, p, seed), block in test.items():
        require(set(block) == set(ENGINES), 'Missing comparison engine')
        require(len({'ndcg' in row for row in block.values()}) == 1, 'Missing retrieval result')
        for e, row in block.items():
            require(row['param'] == winners[c,e], 'Incorrect dev selection')
    expected = {(c,n,p,s): rank for c,n,p,s,rank in metadata['tests']}
    actual = {k: 'ndcg' in block['hayate'] for k, block in test.items()}
    require(len(expected) == len(metadata['tests']) and expected == actual, 'Missing or extra test conditions')
    return calibration, winners, test


def rank_delta(pairs, draws):
    if not pairs:
        return (None,) * 6
    # First average the paired differences for each query over seeds.
    by_seed = [[a-b for a,b in zip(left, right, strict=True)] for left,right in pairs]
    diffs = [mean(values) for values in zip(*by_seed, strict=True)]
    means = sorted(sum(diffs[i] for i in sample) / len(sample) for sample in draws)
    return (mean(diffs), means[49], means[1949], sum(x > 0 for x in diffs),
            sum(x == 0 for x in diffs), sum(x < 0 for x in diffs))


def paired(directory, groups):
    rng = random.Random(20261230)
    draws = [rng.choices(range(32), k=32) for _ in range(2000)]
    with (directory/'paired.tsv').open('w', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow(('corpus size train_pct baseline seeds raw_mean_pp raw_min_pp raw_max_pp '
                         'lemma_mean_pp oov_mean_pp speed_ratio rss_ratio ranking_seeds '
                         'ndcg_delta lo hi positive zero negative').split())
        for (c,n,p), blocks in groups.items():
            for baseline in ENGINES[1:]:
                pairs = [(b['hayate'], b[baseline]) for b in blocks]
                raw = [100 * (a['raw']['f1'] - b['raw']['f1']) for a,b in pairs]
                lemma, oov = [mean(100 * (a[k]['f1'] - b[k]['f1']) for a,b in pairs)
                              for k in ('lemma','oov')]
                speed, memory = [median(a[k] / b[k] for a,b in pairs) for k in ('MB_s','rss_kib')]
                queries = [(a['ndcg'], b['ndcg']) for a,b in pairs if 'ndcg' in a]
                writer.writerow([c,n,p,baseline,len(raw),mean(raw),min(raw),max(raw),lemma,oov,
                                 speed,memory,len(queries),
                                 *(x if x is not None else 'NA' for x in rank_delta(queries, draws))])


def generate(directory):
    metadata = json.loads((directory / 'environment.json').read_text())
    with (directory / 'native.jsonl').open() as f:
        calibration, winners, test = validate([json.loads(line) for line in f], metadata)
    out = ['# C 版の共通辞書ベンチマーク', '',
           '[再現手順・評価条件](../README.md) ・ [標本と正解数](native.jsonl) ・ '
           '[集計値](summary.tsv) ・ [同一条件での差](paired.tsv) ・ [環境と入力ハッシュ](environment.json)', '',
           f'test の実測は {len(test)} 条件 × 3 解析器、速度は {9*len(test)} 回。'
           f'このうち {sum("ndcg" in b["hayate"] for b in test.values())} 条件で JQaRA の32問も評価した。', '',
           '各組は **Hayate / MeCab / Jagger** の順。各 seed の F1（%）と nDCG@10 は算術平均、'
           '速度と最大常駐メモリ（RSS）は各回の中央値を seed 間でも中央値にした。'
           '検索欄の空白と TSV の NA は未測定を示す。', '',
           '## dev の分割 F1 と採用値', '',
           '| コーパス | 解析器 | 候補1 | F1（%） | 候補2 | F1（%） | 採用 |',
           '|---|---|---|---:|---|---:|---|']
    groups = defaultdict(list)
    for (c,n,p,seed), block in sorted(test.items()):
        groups[c,n,p].append(block)
    paired(directory, groups)
    for (c,e), best in winners.items():
        a,b = PARAMS[e]
        out.append(f'| {NAMES[c]} | {e} | {a} | {100*calibration[c,e,a]:.3f} | '
                   f'{b} | {100*calibration[c,e,b]:.3f} | {best} |')
    out.extend(['', '## 学習語と共通辞書の一致率', '',
                '学習量100%の延べ語数（記号込み）を分母にする。品詞4項目は品詞・細分類・活用型・活用形を指す。'
                '各欄の判定は独立で、未知語候補や train から学習した語彙は含めない。', '',
                '| コーパス | 見出し | 延べ語数 | 表層 | 表層と品詞4項目 | 表層と原形 |',
                '|---|---:|---:|---:|---:|---:|'])
    for c, vocabularies in metadata['train_coverage'].items():
        for n, support in vocabularies.items():
            total, known = support['tokens'], support['known']
            require(0 <= min(support['lemma'], support['pos4']) <=
                    max(support['lemma'], support['pos4']) <= known <= total and total > 0,
                    'Impossible training coverage')
            values = ' | '.join(f'{100*support[k]/total:.2f}%' for k in ('known','pos4','lemma'))
            out.append(f'| {NAMES[c]} | {int(n):,} | {total:,} | {values} |')
    with (directory/'summary.tsv').open('w', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow('corpus size train_pct seeds engine test_words oov_words raw raw_min raw_max lemma oov MB_s MB_s_min MB_s_max rss_MiB ranking_seeds ndcg10'.split())
        for corpus in metadata['corpora']:
            out.extend(['', '## ' + NAMES[corpus], '',
                        '| 見出し | train | seed 数 | 正解の辞書外率 | 分割 F1 | 辞書外 F1 | 原形 F1 | MB/s | RSS MiB | nDCG@10 |',
                        '|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|'])
            for (c,n,p), blocks in groups.items():
                if c != corpus:
                    continue
                data = []
                ref = blocks[0]['hayate']
                g, outside = ref['raw']['gold'], ref['oov']['gold']
                for e in ENGINES:
                    rows = [block[e] for block in blocks]
                    seeds = ','.join(str(r['seed']) for r in rows)
                    raw = [r['raw']['f1'] for r in rows]
                    oov, lemma = [mean(r[k]['f1'] for r in rows) for k in ('oov', 'lemma')]
                    speed, rss = [median(r[k] for r in rows) for k in ('MB_s', 'rss_kib')]
                    samples = [r['bytes'] * 1000/t for r in rows for t in r['wall_ns']]
                    ranks = [r for r in rows if 'ndcg' in r]
                    rank_seeds = ','.join(str(r['seed']) for r in ranks)
                    ranking = mean(mean(r['ndcg']) for r in ranks) if ranks else None
                    writer.writerow([c,n,p,seeds,e,g,outside,mean(raw),min(raw),max(raw),lemma,oov,speed,
                                     min(samples),max(samples),rss/1024,
                                     rank_seeds or 'NA',ranking if ranks else 'NA'])
                    data.append([100*mean(raw),100*oov,100*lemma,speed,rss/1024,ranking])
                cells = [' / '.join(f'{v:.{4 if i==5 else 2}f}' for v in values if v is not None)
                         for i, values in enumerate(zip(*data, strict=True))]
                out.append(f'| {n:,} | {p}% | {len(blocks)} | {100*outside/g:.2f}% | ' + ' | '.join(cells) + ' |')
    out.extend(['', 'nDCG@10 の対象 seed は summary.tsv の ranking_seeds に記録した。'
                'JQaRA は形態素解析の学習には使っていない。'])
    (directory/'REPORT.md').write_text('\n'.join(out) + '\n', encoding='utf8')


if __name__ == '__main__':
    generate(Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name('results'))
