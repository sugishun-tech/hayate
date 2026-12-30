"""Synthetic scorer checks and an offline byte-for-byte replay of published aggregates."""
import json
from hashlib import sha256
from pathlib import Path
import shutil
import struct
from tempfile import TemporaryDirectory
import unittest

import check_java
import fit
import native
import relevance
import report
import run

RESULTS = Path(__file__).with_name('results')


class NativeTests(unittest.TestCase):
    def test_utf16_spaces_and_lemma(self):
        text = '𠮟った 犬。'
        tokens = [('𠮟った','𠮟る'),('犬','犬'),('。','。')]
        prediction = native.predictions(text, tokens)
        self.assertEqual(prediction, [(0,4,'𠮟った','𠮟る'),(5,6,'犬','犬')])
        ref = [(0,3,'𠮟っ','𠮟る'),(3,4,'た','た'),(5,6,'犬','いぬ')]
        r = native.score([(text, ref)], [tokens], {'た'})
        self.assertEqual(r['raw'], dict(gold=3, pred=2, tp=1, f1=0.4))
        self.assertEqual(r['oov'], dict(gold=2, pred=2, tp=1, f1=0.5))
        self.assertEqual(r['lemma']['tp'], 0)

    def test_unknown_lemma(self):
        for engine, fields in [('hayate','*\t名詞\t*\t*\t*\t1'), ('mecab','名詞,*,*,*,*,*,*'),
                               ('jagger','名詞,*,*,*,*,*,*')]:
            text = ('犬\t' + fields + '\nEOS\n').encode()
            self.assertEqual(list(native.decode(text, engine)), [[('犬','犬')]])

    def test_jagger_missing_final_tag(self):
        parsed = list(native.decode('犬EOS\n'.encode(), 'jagger'))
        metric = native.score([('犬', [(0, 1, '犬', '犬')])], parsed, set())
        self.assertEqual(metric['raw']['tp'], 1)
        self.assertEqual(metric['lemma']['tp'], 0)
        self.assertEqual(metric['lemma']['pred'], 1)

    def test_reject_bad_output(self):
        with self.assertRaises(ValueError):
            native.predictions('あいう', [('あ','あ'),('う','う')])
        with self.assertRaises(ValueError):
            list(native.decode('犬\tいぬ\n'.encode(), 'hayate'))
        with self.assertRaises(ValueError):
            list(native.decode(b'param.cpp(69) no such file or directory: model/dicrc\n', 'mecab'))
        with self.assertRaises(ValueError):
            list(native.decode('犬\t名詞,一般\nEOS\n'.encode(), 'mecab'))
        with self.assertRaises(ValueError):
            native.score([('犬', [])], [], set())

    def test_tie_break(self):
        self.assertEqual(relevance.ndcg([(0,8,0),(0,3,1)]), 1.0)
        self.assertEqual(relevance.ndcg([(float(i), i, int(i == 0)) for i in range(11)]), 0.0)

    def test_rank_delta(self):
        examples = [([1., 0.], [0., 1.]), ([0., 1.], [1., 0.])]
        draws = [[0, 0], [1, 1]] * 1000
        self.assertEqual(report.rank_delta(examples, draws), (0., 0., 0., 0, 2, 0))
        self.assertEqual(report.rank_delta(examples[:1], draws), (0., -1., 1., 1, 0, 1))
        self.assertEqual(report.rank_delta([], draws), (None,) * 6)

    def test_training_coverage(self):
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            train = folder/'x/p100-s317/train.jsonl'
            train.parent.mkdir(parents=True)
            tokens = [['あ','p','s','*','*','a','*'], ['い','p','s','*','*','b','*'],
                      ['い','p','s','*','*','b','*'], ['う','p','s','*','*','c','*']]
            train.write_text(json.dumps(tokens) + '\n')
            dictionary = folder/'dict-2.csv'
            dictionary.write_text('あ,0,0,0,p,s,*,*,alt,*,*\nい,0,0,0,p,other,*,*,b,*,*\n')
            counts = run.training_coverage(folder, ['x'], [2])
            self.assertEqual(counts['x']['2'], dict(tokens=4, known=3, pos4=1, lemma=2))
            dictionary.write_text(dictionary.read_text().splitlines()[0] + '\n')
            with self.assertRaisesRegex(ValueError, 'Wrong dictionary size'):
                run.training_coverage(folder, ['x'], [2])

    def test_mecab_header(self):
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            path = folder/'sys.dic'
            prefix = struct.pack('<10I', 0,102,0,2,3,3,8,32,0,0) + bytes(40)
            path.write_bytes(prefix + bytes(32))
            (folder/'matrix.bin').write_bytes(bytes(22))
            with self.assertRaisesRegex(ValueError, 'zero costs'):
                fit.check_dictionary(folder, 2)
            path.write_bytes(prefix + struct.pack('<HHHhII', 1,1,1,-5,0,0) + bytes(16))
            fit.check_dictionary(folder, 2)
            with self.assertRaisesRegex(ValueError, 'header'):
                fit.check_dictionary(folder, 1)
            (folder/'matrix.bin').write_bytes(bytes(20))
            with self.assertRaisesRegex(ValueError, 'dimensions'):
                fit.check_dictionary(folder, 2)

    def test_design(self):
        args = (['kwdlc', 'gsd'], [10000,20000,50000,100000,300000,700000],
                [1,5,10,25,50,100], range(317,322))
        _, planned = run.design(*args)
        self.assertEqual((len(planned),sum(row[-1] for row in planned)), (78,20))
        _, full = run.design(*args, custom=True, rank_all=True)
        self.assertEqual((len(full),sum(row[-1] for row in full)), (360,360))

    def test_offline_replay(self):
        with TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            for f in ('environment.json','native.jsonl'):
                shutil.copyfile(RESULTS/f, tmp/f)
            report.generate(tmp)
            for f in ('summary.tsv','REPORT.md','paired.tsv'):
                self.assertEqual((tmp/f).read_bytes(), (RESULTS/f).read_bytes())

    def test_cross_runtime(self):
        row = next(json.loads(line) for line in (RESULTS/'native.jsonl').read_text().splitlines()
                   if json.loads(line)['stage'] == 'test' and json.loads(line)['engine'] == 'hayate')
        h = {'param': float(row['param']),
             'sha256': sha256(''.join(row['model'][x] for x in ('refine.bin','tags.bin')).encode()).hexdigest()}
        for key, field in [('raw','raw'),('oov','raw_oov')]:
            h[field] = dict(row[key], hit=row[key]['tp'])
        ref = dict(corpus=row['corpus'], size=row['size'], pct=row['percent'], seed=row['seed'],
                   train=row['train'], lexicon=row['dictionary'], h=h)
        self.assertEqual(check_java.check([row], [ref]), (1, 1))
        h['sha256'] = 'changed'
        with self.assertRaisesRegex(ValueError, 'Different Hayate model'):
            check_java.check([row], [ref])

    def test_unpaired(self):
        env = json.loads((RESULTS/'environment.json').read_text())
        rows = [json.loads(line) for line in (RESULTS/'native.jsonl').read_text().splitlines()]
        row = next(x for x in rows if x['stage']=='test')
        rows.remove(row)
        with self.assertRaisesRegex(ValueError, 'Missing comparison engine'):
            report.validate(rows, env)
        key = ('corpus', 'seed', 'size', 'percent', 'stage')
        reduced = [x for x in rows if any(x[k] != row[k] for k in key)]
        with self.assertRaisesRegex(ValueError, 'Missing or extra test conditions'):
            report.validate(reduced, env)
        row['train'] = 'changed'
        with self.assertRaisesRegex(ValueError, 'Subset mismatch'):
            report.validate([row], env)


if __name__ == '__main__':
    unittest.main()
