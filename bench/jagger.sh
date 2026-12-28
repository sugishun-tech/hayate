#!/bin/sh
# Run from the repository root. Uses only locally installed tools and models.
# See docs/jagger.md for the pinned versions, output contracts and caveats.
set -eu
exec python3 - "$@" <<'PY'
import hashlib
import json
import os
from pathlib import Path
import random
import statistics
import subprocess
import sys
import tempfile
import time


def sha(data):
    return hashlib.sha256(data).hexdigest()


def spans(tokens):
    pos, bounds, words = 0, set(), set()
    for token in tokens:
        nxt = pos + len(token)
        words.add((pos, nxt))
        pos = nxt
        bounds.add(pos)
    bounds.discard(pos)  # EOS is guaranteed.
    return bounds, words


def metrics(tp, pred, gold):
    return dict(tp=tp, pred=pred, gold=gold,
                precision=tp / pred if pred else float(not gold),
                recall=tp / gold if gold else float(not pred),
                f1=2 * tp / (pred + gold) if pred + gold else 1.0)


def evaluate(source, gold, answer):
    # This evaluation is for spacing-free KWDLC, with LF as the sentence marker.
    predicted = [row.split() for row in answer.decode('utf8').split('\n')]
    if predicted and not predicted[-1]:
        predicted.pop()
    if len(predicted) != len(gold):
        raise ValueError(f'expected {len(gold)} lines, got {len(predicted)}')
    sums = [[0, 0, 0], [0, 0, 0]]
    correct = 0
    counts = []
    for number, (text, ref, hyp) in enumerate(zip(source, gold, predicted), 1):
        if ''.join(hyp) != text:
            raise ValueError(f'surface mismatch in sentence {number}')
        correct += (ref == hyp)
        ref_spans, pred_spans = spans(ref), spans(hyp)
        counts.append((len(ref_spans[0] & pred_spans[0]), len(pred_spans[0]) + len(ref_spans[0])))
        for totals, g, p in zip(sums, ref_spans, pred_spans):
            totals[0] += len(p & g)
            totals[1] += len(p)
            totals[2] += len(g)
    return counts, dict(boundary=metrics(*sums[0]), word=metrics(*sums[1]),
                exact_sentences=correct, sentence_accuracy=correct / len(gold))


def document_sizes(root, source):
    # Verify the sequence against each original file before clustering sentences.
    base = root / 'KWDLC'
    ids = set((base / 'id/split_for_pas/test.id').read_text(encoding='utf8').splitlines())
    breaks, decoded = [0], []
    for path in sorted((base / 'knp').glob('*/*.knp')):
        if path.stem not in ids:
            continue
        words = []
        for row in path.read_text(encoding='utf8').splitlines():
            if row == 'EOS':
                decoded.append(''.join(words))
                words.clear()
            elif row and row[0] not in '#*+@':
                words.append(row.split(' ', 1)[0])
        breaks.append(len(decoded))
    if decoded != source or len(breaks) != len(ids) + 1:
        raise ValueError('KWDLC document order or surface changed')
    return breaks


def paired_boundary_delta(breaks, counts):
    # Paired document-level bootstrap, resampling counts before computing micro F1.
    def collapse(name):
        rows = counts[name]
        return [(sum(x for x, _ in rows[a:b]), sum(y for _, y in rows[a:b]))
                for a, b in zip(breaks, breaks[1:])]
    def f1(rows, indices):
        tp = denom = 0
        for i in indices:
            x, y = rows[i]
            tp += x
            denom += y
        return 2 * tp / denom
    n = len(breaks) - 1
    left, right = collapse('hayate-exact-w'), collapse('mecab-w')
    rng = random.Random(20261228)
    diffs = []
    for _ in range(2000):
        sample = rng.choices(range(n), k=n)
        diffs.append(f1(left, sample) - f1(right, sample))
    diffs.sort()
    return dict(documents=n, replicates=len(diffs), seed=20261228,
                delta=f1(left, range(n)) - f1(right, range(n)),
                percentile_95=[diffs[49], diffs[1949]])


def read_gold(test, raw_gold):
    source = test.decode('utf8').split('\n')
    if not source[-1]:
        source.pop()
    ref, current = [], []
    for row in raw_gold.decode('utf8').split('\n'):
        if row == 'EOS':
            ref.append(current)
            current = []
        elif row:
            current.append(row.split('\t', 1)[0])
    if (current or not source or any(c.isspace() for s in source for c in s)
            or source != [''.join(words) for words in ref]):
        raise ValueError('expected the space-free KWDLC test and matching test.JAG')
    return source, ref


def timing(commands, sample, files):
    if not sample or not sample.endswith(b'\n'):
        raise ValueError('sample must consist of LF-terminated lines')
    n = len(sample)
    nlines = sample.count(b'\n')
    nchar = len(sample.decode('utf8')) - nlines
    copies = ((16 << 20) + n - 1) // n
    size = n * copies
    results = {}
    # Sanity check off the clock. Never store any output text in the report.
    for name, (cmd, kind) in commands.items():
        out = subprocess.check_output(cmd, input=sample)
        if not out:
            raise ValueError(f'no output for {name}')
        if kind == 'wakati' and out.count(b'\n') != nlines:
            raise ValueError(f'wrong sentence count for {name}')
        if kind == 'full' and out.split(b'\n').count(b'EOS') != nlines:
            raise ValueError(f'wrong EOS count for {name}')
        results[name] = dict(argv=cmd, sample_output_bytes=len(out),
                             sample_output_sha256=sha(out), seconds=[])
    with tempfile.TemporaryFile() as inp, open(os.devnull, 'wb') as sink:
        for _ in range(copies):
            inp.write(sample)
        inp.flush()
        names = list(commands)
        for i in range(-1, rounds):
            # Rotate the order instead of timing a long block for each analyzer.
            off = max(i, 0) % len(names)
            for name in names[off:] + names[:off]:
                cmd, _ = commands[name]
                inp.seek(0)
                t0 = time.perf_counter_ns()
                subprocess.run(cmd, stdin=inp, stdout=sink, check=True)
                dt = (time.perf_counter_ns() - t0) / 1e9
                if i >= 0:
                    results[name]['seconds'].append(dt)
    for result in results.values():
        sec = result['seconds']
        med = statistics.median(sec)
        rate = [size / t / 1e6 for t in sec]
        result.update(median_seconds=med, median_MB_s=statistics.median(rate),
                      median_GB_s=statistics.median(rate) / 1000,
                      min_MB_s=min(rate), max_MB_s=max(rate),
                      mad_MB_s=statistics.median(abs(x - statistics.median(rate)) for x in rate),
                      docs_s=statistics.median(nlines * copies / t for t in sec),
                      chars_s=statistics.median(nchar * copies / t for t in sec))
    return dict(files=files, sample_bytes=n, sample_docs=nlines, sample_chars=nchar,
                sample_sha256=sha(sample), copies=copies, input_bytes_including_LF=size,
                cpu=cpu, warmup_processes=1, rounds=rounds, results=results)


args = sys.argv[1:]
all_modes = '--all' in args
gold_mode = '--gold' in args
kw_speed = '--kwdlc' in args
if kw_speed and gold_mode:
    raise SystemExit('choose either --gold (accuracy) or --kwdlc (speed)')
other = [a for a in args if a not in ('--all', '--gold', '--kwdlc')]
if all_modes and other:
    raise SystemExit('choose --all or a single external command')
cpu = int(os.getenv('JAGGER_CPU', '2'))
rounds = int(os.getenv('JAGGER_ROUNDS', '5'))
if rounds < 1:
    raise SystemExit('JAGGER_ROUNDS must be at least 1')
pin = ['taskset', '-c', str(cpu)]
root = Path(os.getenv('JAGGER_ROOT', '../research/jagger-2026-12-03'))
model = root / 'model' / 'kwdlc'
jagger = pin + [str(root / 'src' / 'jagger'), '-m', str(model)]
hayate = pin + ['build/hayate', '-d', 'build/hayate.hyd']
mecab = pin + [os.getenv('MECAB_BIN', '../research/mecab-bench/mecab-0.996/src/mecab'),
               '-r', '/dev/null', '-d', os.getenv('MECAB_DIC', '../research/mecab-bench/dic')]
cmds = {'jagger-w': (jagger + ['-w'], 'wakati')}
if not gold_mode:
    cmds['jagger-full'] = (jagger, 'full')
if all_modes:
    cmds['mecab-w'] = (mecab + ['-Owakati'], 'wakati')
    if not gold_mode:
        cmds['mecab-full'] = (mecab, 'full')
    cmds['hayate-exact-w'] = (hayate + ['-m', 'exact', '-w'], 'wakati')
    cmds['hayate-fast-w'] = (hayate + ['-m', 'fast', '-w'], 'wakati')
    cmds['hayate-point-w'] = (hayate + ['-m', 'point', '-w'], 'wakati')
    if not gold_mode:
        cmds['hayate-full'] = (hayate + ['-m', 'full'], 'full')
if other:
    cmds = {'custom': (pin + other, 'wakati' if gold_mode else 'custom')}

def executable_hashes():
    if not all_modes:
        return {}
    return {f: sha(Path(f).read_bytes()) for f in (jagger[3], mecab[3], hayate[3], hayate[5])}


fingerprints = executable_hashes()
if gold_mode:
    test = (model / 'test').read_bytes()
    raw = (model / 'test.JAG').read_bytes()
    source, ref = read_gold(test, raw)
    results, counts = {}, {}
    seen = set((model / 'train').read_text(encoding='utf8').splitlines())
    fresh_results = {}
    unique, keep = set(), []
    for i, text in enumerate(source):
        if text not in seen and text not in unique:
            keep.append(i)
            unique.add(text)
    for name, (cmd, _) in cmds.items():
        response = subprocess.check_output(cmd, input=test)
        counts[name], scores = evaluate(source, ref, response)
        results[name] = dict(argv=cmd, **scores)
        rows = response.split(b'\n')
        _, fresh_results[name] = evaluate([source[i] for i in keep], [ref[i] for i in keep],
                                          b'\n'.join(rows[i] for i in keep))
    report = dict(test_sha256=sha(test), reference_sha256=sha(raw), docs=len(source),
                  chars=sum(map(len, source)), results=results,
                  train_overlap_sentences=sum(text in seen for text in source),
                  unseen_unique=dict(docs=len(keep), results=fresh_results))
    if all_modes:
        report['boundary_exact_minus_mecab'] = paired_boundary_delta(
            document_sizes(root, source), counts)
elif kw_speed:
    report = timing(cmds, (model / 'test').read_bytes(), ['KWDLC/test'])
else:
    data = sorted(Path('bench/data').glob('*.txt'))
    if not data:
        raise SystemExit('no input files, run from repository root')
    chunks = [p.read_bytes() for p in data]
    if not all(s.endswith(b'\n') for s in chunks):
        raise SystemExit('all input files must end in LF')
    report = timing(cmds, b''.join(chunks), list(map(str, data)))
if all_modes:
    if fingerprints != executable_hashes():
        raise RuntimeError('changed executable or dictionary while measuring')
    report['sha256'] = fingerprints
print(json.dumps(report, indent=2, ensure_ascii=False))
PY
