#!/usr/bin/env bash
# E095: build the variant e095/v-<name> as bin/<name>, run the comparisons and `make daily`. Stops on a failed build.
cd ~/autoresearch/duckdb; name=$1; [ ! -e bin/$name ] || { echo "error: bin/$name exists"; exit 1; }
rm -rf project/src project/duckdb_extension; cp -r e095/v-$name/src e095/v-$name/duckdb_extension project/
find project/src project/duckdb_extension -type f -exec touch {} +
gate=~/autoresearch/gate-e095; [ -d $gate ] || { cp -a ~/autoresearch/gate-e061 $gate; rm -rf $gate/build; }
rm -rf $gate/src $gate/tests $gate/duckdb_extension; cp -r e095/v-$name/src e095/v-$name/tests e095/v-$name/duckdb_extension $gate/
find $gate/src $gate/tests $gate/duckdb_extension -type f -exec touch {} +
./build_ext.sh; grep -E " error|rc " build_ext.log | cut -c1-250
grep -q "^rc 0 " build_ext.log || { echo "BUILD FAILED $name"; exit 1; }
cp build-release/duckdb bin/$name; ls -l --time-style=+%T bin/$name; sha256sum bin/$name
w=$(mktemp -d /tmp/unchained-$name-XXXX); project/duckdb_extension/test/compare_joins.sh $PWD/bin/$name $w > $w/log 2>&1
grep -A2 -E "FAILED|failures" $w/log | cut -c1-250; echo "ok: $(grep -c "^ok" $w/log)"
(cd $gate && make daily > daily.log 2>&1; echo "daily rc $?"; grep -E "tests passed|tests failed|error:|\*\*\*Failed" daily.log | head)
