"""Train the native comparison programs from shared JUMAN rows and train-only labels."""
import hashlib
import json
import shutil
import struct
import subprocess

ME = 'mecab-0.996'
JA = 'jagger-2026-12-03'
JM = 'mecab-jumandic-7.0-20130310'
OPTIONS = {'mecab': ('0.1', '1.0'), 'jagger': ('full', 'coarse')}


def sha(path):
    with path.open('rb') as src:
        return hashlib.file_digest(src, 'sha256').hexdigest()


def run(*args):
    proc = subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    if proc.returncode:
        raise RuntimeError(f'{args[0]} failed with {proc.returncode}\n' + proc.stderr[-1500:].decode(errors='replace'))


def labels(train, outdir, coarse):
    path = outdir / 'training'
    with train.open(encoding='utf8') as src, path.open('w', encoding='utf8') as out:
        for line in src:
            for word, *attrs in json.loads(line):
                if len(attrs) != 6 or any(',' in x for x in attrs) or '\t' in word:
                    raise ValueError('Unrepresentable training label')
                if coarse:
                    attrs[2:4] = ['*', '*']
                out.write(word + '\t' + ','.join(attrs) + ',*\n')
            out.write('EOS\n')
    return path


def check_dictionary(folder, size):
    # MeCab 0.996 little-endian native header followed by trie and 16-byte Tokens.
    with (folder / 'sys.dic').open('rb') as src:
        _, version, kind, n, left, right, trie, entries, _, _ = struct.unpack('<10I', src.read(40))
        if (version, kind, n, entries) != (102, 0, size, 16*size) or min(left, right) < 2:
            raise ValueError('Unexpected MeCab dictionary header')
        src.seek(72 + trie)
        values = struct.iter_unpack('<HHHhII', src.read(entries))
        if not any(word_cost for _, _, _, word_cost, _, _ in values):
            raise ValueError('MeCab dictionary still has zero costs')
    matrix = folder / 'matrix.bin'
    if matrix.stat().st_size != 4 + 2*left*right:
        raise ValueError('Unexpected MeCab transition dimensions')


def check_loaded(command, size):
    # The pinned MeCab returns 1 after a successful -D dump and may return 0 on errors.
    result = subprocess.run([*command, '-D'], capture_output=True, text=True)
    lines = result.stdout.splitlines()
    expected = f'filename:\t{command[-1] / "sys.dic"}'
    if result.returncode != 1 or not lines or lines[0] != expected or f'size:\t{size}' not in lines:
        raise ValueError(f'Unexpected MeCab -D output: {result.stdout[:500]}')


def mecab(tool, train, dictionary, outdir, cost):
    """Strip every distributed context ID and cost. Build a seed dictionary and fit CRF."""
    m, jm = tool / ME / 'src', tool / JM
    seed, compiled = outdir / 'seed', outdir / 'model'
    seed.mkdir()
    compiled.mkdir()
    for f in ('char.def', 'rewrite.def', 'feature.def', 'dicrc'):
        shutil.copyfile(jm / f, seed / f)
    (seed / 'pos-id.def').write_text('* 1\n')
    (seed / 'matrix.def').write_text('1 1\n0 0 0\n')
    with (jm / 'unk.def').open(encoding='utf8') as src, (seed / 'unk.def').open('w', encoding='utf8') as out:
        for row in src:
            name, _, _, _, entries = row.split(',', 4)
            out.write(f'{name},0,0,0,{entries}')
    with dictionary.open(encoding='utf8') as src, (seed / 'common.csv').open('w', encoding='utf8') as dest:
        for row in src:
            word, _, _, _, attrs = row.split(',', 4)
            dest.write(word + ',0,0,0,' + attrs)
    def index(folder):
        run(m / 'mecab-dict-index', '-d', folder, '-o', folder, '-f', 'UTF-8', '-t', 'UTF-8')
    index(seed)
    with (outdir / 'log').open('wb') as log:
        result = subprocess.run([m / 'mecab-cost-train', '-d', seed, '-c', cost, '-e', '0.02', '-p', '1',
                                 labels(train, outdir, False), outdir / 'weights'], stdout=log, stderr=log)
    if result.returncode:
        tail = (outdir/'log').read_bytes()[-1500:].decode(errors='replace')
        raise RuntimeError(f'MeCab training failed ({result.returncode})\n{tail}')
    run(m / 'mecab-dict-gen', '-d', seed, '-o', compiled, '-m', outdir / 'weights')
    # Drop large training-only intermediates before indexing the new dictionary.
    shutil.rmtree(seed)
    (outdir / 'training').unlink()
    for path in outdir.glob('weights*'):
        path.unlink()
    index(compiled)
    check_dictionary(compiled, int(dictionary.stem.split('-')[-1]))
    for path in compiled.iterdir():
        if path.name not in {'sys.dic', 'unk.dic', 'matrix.bin', 'char.bin', 'dicrc'}:
            path.unlink()
    return [m / 'mecab', '-r', '/dev/null', '-d', compiled]


def jagger(tool, train, dictionary, outdir, candidate):
    j = tool / JA / 'src'
    coarse = candidate == 'coarse'
    if coarse:
        with dictionary.open(encoding='utf8') as src, (outdir / 'coarse.csv').open('w', encoding='utf8') as out:
            for line in src:
                fields = line.split(',')
                fields[6:8] = ['*', '*']
                out.write(','.join(fields))
        dictionary = outdir / 'coarse.csv'
    run(j / 'train_jagger', '-m', outdir, '-d', dictionary, labels(train, outdir, coarse))
    (outdir / 'patterns').unlink()
    return [j / 'jagger', '-m', outdir]
