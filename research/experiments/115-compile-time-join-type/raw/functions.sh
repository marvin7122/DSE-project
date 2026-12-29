# Sourced by the scripts of E115, on the server in the directory above e115/. `e115/v-<name>` hold `src` and
# `duckdb_extension` of one source; every script builds from its own copy of them, `e115/project-<purpose>`.
source e108/common.sh
e=$PWD/e115
options=(-G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0)

copy_project() { # <purpose> <source copy>
  rm -rf $e/project-$1; mkdir -p $e/project-$1; cp -r $2/src $2/duckdb_extension $e/project-$1/
  find $e/project-$1 -type f -exec touch {} +
}

# The padding of E104 moves the code of every translation unit of the extension; layout 1 is the plain build.
pad() { # <purpose> <layout>
  local k=0 bytes file
  for file in $(cd $e/project-$1 && ls duckdb_extension/src/*.cpp src/*.cpp | LC_ALL=C sort); do
    k=$((k + 1)); bytes=$((16 * ((37 * $2 + 23 * k) % 61 + 1)))
    sed -i "1i asm(\".pushsection .text.dse_layout_padding_$k,\\\\\"axR\\\\\",@progbits\\\\n.skip $bytes, 0xcc\\\\n.popsection\");" $e/project-$1/$file
  done
}

build() { # <name> <source copy> <layout>
  [ ! -e bin/e115-$1 ] || { echo "error: bin/e115-$1 exists"; return 1; }
  copy_project release $2
  if [ $3 != 1 ]; then pad release $3; fi
  cmake -S src -B $e/build-release "${options[@]}" -DCMAKE_BUILD_TYPE=Release -DDUCKDB_EXTENSION_CONFIGS=$e/project-release/duckdb_extension/extension_config.cmake > $e/build-$1.log 2>&1 && cmake --build $e/build-release -j 30 >> $e/build-$1.log 2>&1 || { grep -E "error" $e/build-$1.log | head; echo "BUILD FAILED $1"; return 1; }
  cp $e/build-release/duckdb bin/e115-$1; echo "built e115-$1 $(sha256sum bin/e115-$1 | cut -c1-16)"
}

# The order rotates from pair to pair of rounds and turns around in every second round.
turned() { # <round> <name>...
  local round=$1; shift; local order=($(rotated $(((round + 1) / 2)) "$@")) reversed=() i
  if ((round % 2 == 0)); then for ((i = ${#order[@]} - 1; i >= 0; --i)); do reversed+=("${order[$i]}"); done; order=("${reversed[@]}"); fi
  echo "${order[@]}"
}
