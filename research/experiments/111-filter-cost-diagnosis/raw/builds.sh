#!/usr/bin/env bash
# E111: build the variants, one lock per build.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh
python3 -I e111/variants.py
for v in base-l2 base-l3 c-l2 c-l3 built neither t-base t-c t-built t-neither; do locked ./e111/build.sh $v; done
