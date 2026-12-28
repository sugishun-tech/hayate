"""Exhaustive non-DP oracle for short inputs, independent of the trie and decoder.
Reads the TSV and the dense cost matrix serialized at the end of a model.
"""
import struct


def paths(text, rows, cost, i=0, prev=0):
    if i == len(text):
        yield cost(prev, 0), []
        return
    for word_id, (surface, left, right, weight, lemma) in enumerate(rows):
        if text.startswith(surface, i):
            for tail, path in paths(text, rows, cost, i+len(surface), right):
                yield (weight + cost(prev, left) + tail,
                       [(i, word_id, right, surface, lemma)] + path)


def solve(text, tsv, model):
    raw = model.read_bytes()
    n, = struct.unpack_from('<I', raw, 8)
    matrix = struct.unpack_from(f'<{n*n}h', raw, len(raw) - n*n*2)
    rows = []
    # Compiler assigns IDs by lexicographic surface then source order.
    for line in tsv.read_text().splitlines():
        s, lemma, pos, reading, ct, cf, w, l, r = line.split('\t')
        rows.append((s, int(l), int(r), int(w), lemma))
    rows.sort(key=lambda row: row[0])
    def key(item):
        cost, path = item
        # EOS first breaks ties on right ID. Each predecessor on
        # (start, word id, predecessor right ID), back to the BOS.
        return cost, tuple((r, i, wid) for i, wid, r, _, _ in reversed(path))
    v, path = min(paths(text, rows, lambda r,l: matrix[r*n+l]), key=key)
    return v, [(s, lemma) for _, _, _, s, lemma in path]
