#!/bin/sh
# Simulated events only. Includes process initialization and validation.
set -eu
for mode in exact fast; do
    "${VALGRIND:-valgrind}" --tool=cachegrind --cache-sim=yes --branch-sim=yes \
        --I1=32768,8,64 --D1=49152,12,64 --LL=33554432,16,64 \
        --cachegrind-out-file=build/cg."$mode" build/speed build/hayate.hyd "$mode" build/corpora/mixed9.txt 300000 1
done
