#!/bin/sh
set -eu
out=${1:-build/accuracy}
mkdir -p "$out"
export PYTHONPATH=python${PYTHONPATH:+:$PYTHONPATH}
for dataset in gold gold_holdout; do
    python3 tests/accuracy.py "tests/$dataset.tsv" --by-genre > "$out/$dataset-hayate.json"
    if test -n "${MECAB_DIC:-}"; then
        python3 tests/accuracy.py "tests/$dataset.tsv" --mecab --by-genre > "$out/$dataset-mecab.json"
    fi
done
if test -n "${MECAB_DIC:-}"; then
    python3 tests/accuracy.py --compare > "$out/comparison.json"
fi
