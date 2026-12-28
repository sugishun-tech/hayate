"""Replay the project's IPA-oriented examples with each segmentation convention."""
from pathlib import Path
import json
from accuracy import dataset, index_tokens
from hayate import Analyzer

def measure(a, mode, path):
    docs = list(dataset(path))
    right, pred, gold, exact = 0, 0, 0, 0
    differences = []
    for genre, text, expected in docs:
        words = a.analyze(text, mode)
        output = index_tokens(text,words)
        right += len(expected.keys() & output.keys())
        pred += len(output)
        gold += len(expected)
        exact += output.keys()==expected.keys()
        if output.keys()!=expected.keys():
            differences.append(dict(text=text, expected=[item['surface'] for item in expected.values()],
                                    predicted=[item['surface'] for item in words]))
    return dict(docs=len(docs),exact=exact,correct=right,gold=gold,predicted=pred,
                word_f1=2*right/(pred+gold),differences=differences)

if __name__ == "__main__":
    with Analyzer() as a:
        result = {p.name:{m:measure(a,m,p) for m in ("full","swift","balanced","refine")}
                  for p in (Path("tests/gold.tsv"),Path("tests/gold_holdout.tsv"))}
    print(json.dumps(result,indent=2,ensure_ascii=False))
