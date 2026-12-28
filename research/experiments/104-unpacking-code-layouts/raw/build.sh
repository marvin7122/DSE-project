#!/usr/bin/env bash
# E104: build bin/e104-<source><layout> for <source> in e104/{old,new} and layouts 1 to 5. Layout 1 is the plain build; in the
# others every translation unit of the extension starts with unused padding in a section of its own. The build lock is
# held per binary. Stops on a failed build or if a binary exists.
set -euo pipefail
cd ~/autoresearch/duckdb; rm -f e104/DONE_build; trap "touch ~/autoresearch/duckdb/e104/DONE_build" EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
for layout in 1 2 3 4 5; do for source in old new; do
  name=e104-$source$layout; [ ! -e bin/$name ] || { echo "error: bin/$name exists"; exit 1; }
  flock 9
  rm -rf project/src project/duckdb_extension; cp -r e104/$source/src e104/$source/duckdb_extension project/
  if [ $layout -gt 1 ]; then
    k=0
    for file in $(cd project && ls duckdb_extension/src/*.cpp src/*.cpp | LC_ALL=C sort); do
      k=$((k + 1)); bytes=$((16 * ((37 * layout + 23 * k) % 61 + 1)))
      sed -i "1i asm(\".pushsection .text.dse_layout_padding_$k,\\\\\"axR\\\\\",@progbits\\\\n.skip $bytes, 0xcc\\\\n.popsection\");" project/$file
      echo "$name $k $file $bytes"
    done > e104/padding-$name.txt
  fi
  find project/src project/duckdb_extension -type f -exec touch {} +
  ./build_ext.sh; grep -q "^rc 0 " build_ext.log || { echo "BUILD FAILED $name"; grep -E "error" build_ext.log | head; exit 1; }
  cp build-release/duckdb bin/$name; echo "$name $(sha256sum bin/$name | cut -c1-16) $(date +%T)"
  flock -u 9; sleep 5
done; done
