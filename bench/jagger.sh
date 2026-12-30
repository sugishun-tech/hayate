#!/bin/sh
# The historical shortcuts use the same checks and JSON as bench/race/run.py.
set -eu
engines=jagger,hayate
dataset=mixed9
task=speed
for arg do
    case "$arg" in
        --all)
            engines=mecab,jagger,hayate
            if [ -n "${MECAB_JUMAN:-}" ]; then engines=mecab-juman,$engines; fi ;;
        --gold|--kwdlc)
            if [ "$dataset" = test ]; then
                echo "choose one of --gold and --kwdlc" >&2
                exit 2
            fi
            dataset=test
            if [ "$arg" = --gold ]; then task=accuracy; fi ;;
        *) echo "usage: bench/jagger.sh [--all] [--kwdlc|--gold]" >&2; exit 2 ;;
    esac
done
exec python3 -B bench/race/run.py --dataset "$dataset" --task "$task" \
    --engines "$engines" --cpu "${JAGGER_CPU:-2}" --rounds "${JAGGER_ROUNDS:-5}" \
    --mecab "${MECAB_BIN:-../research/mecab-bench/mecab-0.996/src/mecab}" \
    --mecab-dic "${MECAB_DIC:-../research/mecab-bench/dic}"
