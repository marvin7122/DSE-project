#!/usr/bin/env bash
cd ~/autoresearch/duckdb; rm -f DONE_E095V; trap "touch ~/autoresearch/duckdb/DONE_E095V" EXIT
[ -e build67.sh.before-e095 ] || cp build67.sh build67.sh.before-e095
grep -q "BUILD FAILED" build67.sh || sed -i 's/^\(\.\/build_ext\.sh; grep .*\); cp build-release\/duckdb bin\/\$name$/\1\ngrep -q "^rc 0 " build_ext.log || { echo "BUILD FAILED $name"; wait; exit 1; }\ncp build-release\/duckdb bin\/$name/' build67.sh
for v in late onethread; do echo "== $v"; bash e095/build95.sh $v > e095/build-$v.log 2>&1; echo "rc $?"; cat e095/build-$v.log; done
cp -n bin/blocks bin/control95
