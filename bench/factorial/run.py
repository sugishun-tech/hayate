#!/usr/bin/env python3
"""Reproduce native Hayate, Jagger and MeCab trials with the shared factorial inputs."""
import argparse
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from urllib.request import urlopen

import campaign
from campaign import SRC
from fit import JA, ME, JM, sha
import report

HERE = Path(__file__).resolve().parent
SOURCES = {
    'mecab_0.996.orig.tar.gz': (
        'https://deb.debian.org/debian/pool/main/m/mecab/mecab_0.996.orig.tar.gz',
        'e073325783135b72e666145c781bb48fada583d5224fb2490fb6c1403ba69c59'),
    JA + '.tar.gz': (
        'https://www.tkl.iis.u-tokyo.ac.jp/~ynaga/jagger/' + JA + '.tar.gz',
        'ca0c0ad363e92074b993d4dd90aad19ecb20e42aaef0a5754e0357b56eb47298'),
    JM + '.tar.gz': (
        'https://distfiles.macports.org/mecab/' + JM + '.tar.gz',
        'eaf216758edee9a159bc3d02507007318686b9537943268c4565cc1f9ef07f15')
}


def download(cache, name, offline):
    path = cache / name
    url, checksum = SOURCES[name]
    if not path.is_file() and not offline:
        with TemporaryDirectory(dir=cache) as tmp:
            candidate = Path(tmp) / name
            with urlopen(url, timeout=180) as stream, candidate.open('wb') as dest:
                shutil.copyfileobj(stream, dest)
            if sha(candidate) != checksum:
                raise ValueError(name)
            candidate.replace(path)
    if sha(path) != checksum:
        raise ValueError(name)
    return path


def build(tool, cache, grid, offline):
    subprocess.run(['make', '-B', 'build/hayate'], cwd=SRC, check=True)
    subprocess.run(['cc', '-Wall', '-Wextra', '-O2', HERE/'clock.c', '-o', tool/'clock'], check=True)
    for name in SOURCES:
        files = []
        if name.startswith(JM):
            files = [JM+'/'+f for f in ('char.def', 'rewrite.def', 'feature.def', 'dicrc', 'unk.def')]
        archive = grid/'juman.tar.gz' if files and (grid/'juman.tar.gz').is_file() else download(cache, name, offline)
        if sha(archive) != SOURCES[name][1]:
            raise ValueError('Archive checksum mismatch')
        subprocess.run(['tar', '-xzf', archive, '-C', tool, *files], check=True)
    for program, args in ((ME, ['--disable-shared', '--enable-static', '--enable-utf8-only',
                                'CXXFLAGS=-O3 -DNDEBUG -std=gnu++11']),
                          (JA, ['CXXFLAGS=-O3 -DNDEBUG'])):
        subprocess.run(['./configure', *args], cwd=tool/program, check=True)
        subprocess.run(['make', '-j2'], cwd=tool/program, check=True)


def training_coverage(grid, corpora, sizes):
    """Count token occurrences with an exact dictionary label; never consult test gold."""
    counts, result, vocab = {}, {}, set()
    for c in corpora:
        with (grid/c/'p100-s317/train.jsonl').open(encoding='utf8') as stream:
            counts[c] = Counter(tuple(row[:6]) for line in stream for row in json.loads(line))
        vocab.update(row[0] for row in counts[c])
        result[c] = {}
    for size in sizes:
        entries = {}
        with (grid/f'dict-{size}.csv').open(encoding='utf8') as stream:
            previous, i = '', 0
            for i, line in enumerate(stream, 1):
                word, _, _, _, attrs = line.split(',', 4)
                if word <= previous:
                    raise ValueError('Dictionary must have strictly increasing surfaces')
                previous = word
                if word in vocab:
                    entries[word] = tuple(attrs.split(',')[:5])
            if i != int(size):
                raise ValueError('Wrong dictionary size')
        for c, freq in counts.items():
            known = pos4 = lemma = 0
            for token, n in freq.items():
                entry = entries.get(token[0])
                if entry:
                    known += n
                    pos4 += n * (entry[:4] == token[1:5])
                    lemma += n * (entry[4] == token[5])
            result[c][str(size)] = dict(tokens=freq.total(), known=known, pos4=pos4, lemma=lemma)
    return result


def manifest(grid, tool, corpora, cpus, java):
    def version(name):
        return subprocess.check_output([name, '--version'], text=True).splitlines()[0]
    cpu = next(line.split(':', 1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines()
               if line.startswith('model name'))
    files = [SRC/'build/hayate', tool/'clock', tool/JA/'src/train_jagger', tool/JA/'src/jagger',
             *(tool/ME/'src'/name for name in ['mecab', 'mecab-cost-train', 'mecab-dict-gen', 'mecab-dict-index']),
             java/'inputs.py', java/'trainh.py', java/'fasttags.py',
             SRC/'precision/train.c', SRC/'precision/lex.py', SRC/'tags/train.py',
             *(tool/JM/name for name in ('dicrc','feature.def','rewrite.def','unk.def','char.def'))]
    splits = {}
    for corpus in corpora:
        folder = grid/corpus
        entries = json.loads((folder/'subsets.json').read_text())
        for key, data in entries.items():
            if sha(folder/key/'train.jsonl') != data['sha256']:
                raise ValueError('Changed shuffled training subset')
        splits[corpus] = {'subsets': entries, 'split': json.loads((folder/'split.json').read_text())}
        for split in ('dev', 'test'):
            for ext in ('txt', 'gold'):
                name = split + '.' + ext
                if sha(folder/name) != splits[corpus]['split']['splits'][split]['sha256'][name]:
                    raise ValueError(f'Changed {corpus} {name}')
    dictionaries = json.loads((grid/'dictionaries.json').read_text())
    for size, expected in dictionaries.items():
        if sha(grid/f'dict-{size}.csv') != expected:
            raise ValueError('Changed dictionary')
    return dict(host=f'{platform.system()} {platform.release()} {platform.machine()}', cpu=cpu,
                logical_cpus=cpus, cc=version('cc'), cxx=version('c++'), python=platform.python_version(),
                source=SOURCES, sha256={p.name: sha(p) for p in files}, corpora=splits,
                dictionaries=dictionaries, train_coverage=training_coverage(grid, corpora, dictionaries),
                retrieval={p: sha(grid/'input'/p) for p in ('queries.txt', 'qrels.tsv', 'docs.txt')})


def design(corpora, sizes, rates, seeds, custom=False, rank_all=False):
    # By default use five permutations at 10k and 100k, and vary training volume at 10k.
    grid = {}
    tests = []
    for n in sizes:
        pp = rates if custom or n == 10000 else (100,)
        ss = seeds if custom or n in (10000, 100000) else (317,)
        grid[n] = pp, ss
        tests.extend([c, n, p, s, campaign.ranked(n, p, s, rank_all)]
                     for c in corpora for p in pp for s in ss)
    return grid, tests


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--java-repo', type=Path, required=True, help='patched elasticsearch-analysis-hayate checkout')
    ap.add_argument('--grid', type=Path, required=True, help='prepared train subsets and dictionaries')
    ap.add_argument('--work', type=Path, default=SRC/'build/native-grid')
    ap.add_argument('--cache', type=Path, default=SRC/'build/native-cache')
    ap.add_argument('--cpus', help='one CPU, or one CPU per corpus, comma-separated')
    ap.add_argument('--corpora', default='kwdlc,gsd')
    ap.add_argument('--sizes', help='override dictionary sizes, comma-separated')
    ap.add_argument('--rates', help='override training percentages')
    ap.add_argument('--seeds', help='override training seeds')
    ap.add_argument('--offline', action='store_true')
    ap.add_argument('--full', action='store_true', help='cross every factor, ranking every model')
    args = ap.parse_args()
    java = args.java_repo.resolve()/'benchmarks/analysis/matched/factorial'
    sys.path.insert(1, str(java))
    import inputs, trainh
    corpora = args.corpora.split(',')
    if not set(corpora) <= {'kwdlc','gsd','kyoto'} or len(set(corpora)) != len(corpora):
        ap.error('Check corpus names')
    def subset(value, choices):
        vals = tuple(map(int, value.split(','))) if value else choices
        if len(set(vals)) != len(vals) or not set(vals) <= set(choices):
            ap.error(f'Select from {choices}')
        return vals
    allowed = sorted(os.sched_getaffinity(0))
    cpus = subset(args.cpus, allowed) if args.cpus else allowed[:1]
    if len(cpus) not in (1, len(corpora)):
        ap.error('Use one logical CPU or one per corpus')
    sizes = subset(args.sizes, inputs.SIZES)
    rates = subset(args.rates, inputs.RATES)
    seeds = subset(args.seeds, inputs.SEEDS)
    grid, work, cache = [p.resolve() for p in (args.grid, args.work, args.cache)]
    for folder in (work, cache):
        folder.mkdir(parents=True, exist_ok=True)
    tool, rows = work/'tools', work/'rows'
    tool.mkdir(exist_ok=True)
    rows.mkdir(exist_ok=True)
    if not (tool/'ready').exists():
        build(tool, cache, grid, args.offline)
        (tool/'ready').touch()
    trainh.setup(grid, SRC, sorted(set(sizes) | {10000}))
    if max(sizes) >= 100000:
        import fasttags
        fasttags.setup(grid, SRC, [n for n in sizes if n >= 100000])
    metadata = manifest(grid, tool, corpora, cpus, java)
    experiments, metadata['tests'] = design(
        corpora, sizes, rates, seeds, bool(args.full or args.sizes or args.rates or args.seeds), args.full)
    metadata_path = work/'environment.json'
    text = json.dumps(metadata, ensure_ascii=False, indent=2) + '\n'
    if metadata_path.exists() and metadata_path.read_text() != text:
        raise ValueError('Use a fresh --work directory for changed sources, inputs or CPUs')
    metadata_path.write_text(text)
    for size, (percentages, replicates) in experiments.items():
        with ProcessPoolExecutor(max_workers=len(cpus) if size == 10000 else 1) as pool:
            jobs = [pool.submit(campaign.run, grid, tool, rows, c, cpus[i % len(cpus)] if size == 10000 else cpus[0], [size],
                                percentages, replicates,
                                rank_all=args.full) for i, c in enumerate(corpora)]
            for job in jobs:
                job.result()
    report.collect(rows, work)
    report.generate(work)
    print(work/'REPORT.md')


if __name__ == '__main__':
    main()
