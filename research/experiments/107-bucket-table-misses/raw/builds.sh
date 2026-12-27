#!/usr/bin/env bash
# E107: build the three variants. The sources lie in e107/base/{src,duckdb_extension}.
set -eu; cd ~/autoresearch/duckdb; source e107/common.sh
for v in control count unchained; do mkdir -p e107/v-$v; cp -r e107/base/src e107/base/duckdb_extension e107/v-$v/; done
python3 -I e107/instrument.py e107/v-count
python3 -I e107/variant.py e107/v-unchained
builds() { for v in count control unchained; do ./e107/build.sh $v; done; }
locked builds
