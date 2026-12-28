#!/usr/bin/env bash
# E108: build the variants. The sources lie in e108/v-{control,overflow,filter}; the count build and the bound come from
# the control's source.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh
for v in count unchained; do cp -r e108/v-control e108/v-$v; done
python3 -I e108/instrument.py e108/v-count
python3 -I e108/variant.py e108/v-unchained
for v in count control overflow filter unchained; do locked ./e108/build.sh $v; done
