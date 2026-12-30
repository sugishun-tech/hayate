"""Score the same original UTF-16 tokens for all native CLIs and measure full output."""
from functools import lru_cache
import json
import math
from statistics import median
import subprocess
from tempfile import TemporaryFile
import unicodedata



def excluded(text):
    return all(ch.isspace() or unicodedata.category(ch)[0] in 'PS' for ch in text)


@lru_cache(maxsize=1)
def vocabulary(path):
    with path.open(encoding='utf8') as src:
        return {line.partition(',')[0] for line in src}


@lru_cache(maxsize=2)
def references(base, split):
    text = (base / (split + '.txt')).read_bytes()
    records = []
    with (base / (split + '.gold')).open(encoding='utf8') as labels:
        for line, gold in zip(text.decode().split('\n')[:-1], labels, strict=True):
            utf16 = line.encode('utf-16-le')
            expected = []
            for start, end, surface, lemma, *_ in json.loads(gold):
                if utf16[start * 2:end * 2] != surface.encode('utf-16-le'):
                    raise ValueError('Bad gold offset')
                if not excluded(surface):
                    expected.append((start, end, surface, lemma))
            records.append((line, expected))
    if not text.endswith(b'\n') or not records:
        raise ValueError('Missing final newline or no input')
    return text, records


def decode(output, engine):
    sent = []
    for row in output.decode().split('\n'):
        if row == 'EOS':
            yield sent
            sent = []
        elif engine == 'jagger' and row.endswith('EOS') and '\t' not in row:
            # Sparse models may emit a final surface immediately followed by EOS.
            # Keep that literal span, never infer a missing lemma from gold.
            yield [*sent, (row[:-3], None)]
            sent = []
        elif row:
            surface, sep, features = row.partition('\t')
            if not sep or not surface:
                raise ValueError('Malformed token')
            fields = features.split('\t' if engine == 'hayate' else ',')
            index = 0 if engine == 'hayate' else 4
            if len(fields) <= index:
                raise ValueError('No lemma field in native CLI output')
            lemma = fields[index]
            sent.append((surface, surface if lemma == '*' else lemma))
    if sent:
        raise ValueError('Truncated CLI output')


def predictions(line, parsed):
    i = pos = 0
    tokens = []
    for surface, lemma in parsed:
        while i < len(line) and line[i].isspace() and not line.startswith(surface, i):
            pos += len(line[i].encode('utf-16-le')) // 2
            i += 1
        if not line.startswith(surface, i):
            raise ValueError('Non-space gap or CLI rewrote token')
        end = pos + len(surface.encode('utf-16-le')) // 2
        if not excluded(surface):
            tokens.append((pos, end, surface, lemma))
        i += len(surface)
        pos = end
    if line[i:].strip():
        raise ValueError('Missing CLI tokens')
    return tokens


def keys(tokens, vocab, gold):
    raw = {(s, e) for s, e, _, _ in tokens}
    base = {(s, e, lemma) for s, e, _, lemma in tokens if lemma or not gold}
    oov = {(s, e) for s, e, word, _ in tokens if word not in vocab}
    return raw, base, oov


def score(records, parsed, vocab):
    counts = {key: [0, 0, 0] for key in ('raw', 'lemma', 'oov')}
    for (line, gold), tokens in zip(records, parsed, strict=True):
        pred = predictions(line, tokens)
        for total, g, p in zip(counts.values(), keys(gold, vocab, True), keys(pred, vocab, False), strict=True):
            total[0] += len(g)
            total[1] += len(p)
            total[2] += len(g & p)
    result = {}
    for name, (g, p, hit) in counts.items():
        result[name] = {'gold': g, 'pred': p, 'tp': hit, 'f1': 2*hit/(g+p) if g+p else None}
    return result


def evaluate(engine, command, corpus, dictionary, cpu, *, split='test', clock=None, rounds=3):
    text, records = references(corpus, split)
    bind = ['taskset', '-c', str(cpu)]
    output = subprocess.check_output([*bind, *command], input=text)
    result = score(records, decode(output, engine), vocabulary(dictionary))
    if engine == 'jagger':
        missing = sum(lemma is None for sentence in decode(output, engine) for _, lemma in sentence)
        if missing:
            words = subprocess.check_output([*bind, *command, '-w'], input=text).decode().split('\n')
            if words.pop() or any(' '.join(s for s, _ in sent).split() != line.split()
                                  for sent, line in zip(decode(output, engine), words, strict=True)):
                raise ValueError('Truncated final tag and ambiguous segmentation')
            result['missing_final_tags'] = missing
    if rounds:
        copies = math.ceil(1048576 / len(text))
        times, rss = [], []
        with TemporaryFile() as data:
            data.write(text * copies)
            for _ in range(rounds):
                data.seek(0)
                ns, kb = map(int, subprocess.check_output([*bind, clock, *command], stdin=data).split())
                times.append(ns)
                rss.append(kb)
        size = copies * len(text)
        result.update(bytes=size, wall_ns=times, maxrss_kib=rss,
                      MB_s=median(size * 1000 / t for t in times), rss_kib=median(rss))
    return result
