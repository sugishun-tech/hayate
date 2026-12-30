#!/usr/bin/env python3
"""Check the Hayate model digests in the Java benchmark for every native trial."""
import argparse
from hashlib import sha256
import json
from pathlib import Path


def check(native, pairs):
    shared = hits = 0
    java = {(r['corpus'], r['size'], r['pct'], r['seed']): r for r in pairs}
    for row in native:
        if row['stage'] != 'test' or row['engine'] != 'hayate':
            continue
        key = row['corpus'], row['size'], row['percent'], row['seed']
        if key not in java:
            raise ValueError(f'Missing Java trial for {key}')
        j = java[key]
        model = sha256(''.join(row['model'][file] for file in ('refine.bin','tags.bin')).encode()).hexdigest()
        if (j['h']['sha256'] != model or float(row['param']) != j['h']['param']
                or row['train'] != j['train'] or row['dictionary'] != j['lexicon']):
            raise ValueError(f'Different Hayate model or input for {key}')
        shared += 1
        # The CLI and Lucene tokenizer may have different punctuation rules.
        hits += all(row[field][a] == j['h'][profile][b]
                    for field, profile in [('raw','raw'),('oov','raw_oov')]
                    for a,b in [('gold','gold'),('pred','pred'),('tp','hit')])
    if not shared:
        raise ValueError('No native Hayate trials')
    return shared, hits


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('java_pairs', type=Path)
    parser.add_argument('--native', type=Path, default=Path(__file__).parent/'results/native.jsonl')
    args = parser.parse_args()
    with args.native.open() as native, args.java_pairs.open() as pairs:
        shared, hits = check(map(json.loads, native), map(json.loads, pairs))
    print(f'Matched training input, dictionary and model hashes for {shared} trials')
    print(f'Same raw and OOV counts for {hits}/{shared} trials')


if __name__ == '__main__':
    main()
