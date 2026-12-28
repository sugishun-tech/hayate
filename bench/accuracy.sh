#!/bin/sh
set -eu
out=${1:-build/accuracy}
mkdir -p "$out"
export PYTHONPATH=python${PYTHONPATH:+:$PYTHONPATH}
for dataset in gold gold_holdout; do
    for mode in full fast point search; do
        python3 tests/accuracy.py "tests/$dataset.tsv" "$mode" --by-genre > "$out/$dataset-$mode.json"
    done
    python3 tests/accuracy.py "tests/$dataset.tsv" full --mini --by-genre > "$out/$dataset-mini.json"
    if test -n "${MECAB_DIC:-}"; then
        python3 tests/accuracy.py "tests/$dataset.tsv" full --mecab --by-genre > "$out/$dataset-mecab.json"
    fi
done
if test -n "${MECAB_DIC:-}"; then
    python3 tests/accuracy.py --compare > "$out/comparison.json"
fi
