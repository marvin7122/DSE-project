#!/usr/bin/env bash
# E098: build the shim and write the wrappers of bin/packed4: one per allocator setting and one per set of cores.
source "$(dirname "$0")/common.sh"
gcc -O2 -Wall -Wextra -shared -fPIC e098/hugeshim.c -o e098/hugeshim.so -ldl
wrapper() { printf '#!/bin/sh\nexec %s "$@"\n' "$1" > e098/$2; chmod +x e098/$2; }
wrapper "$binary" duck-plain
wrapper "env LD_PRELOAD=$PWD/e098/hugeshim.so $binary" duck-shim
wrapper "env GLIBC_TUNABLES=glibc.malloc.hugetlb=1 $binary" duck-glibc
wrapper "env LD_PRELOAD=$PWD/e098/hugeshim.so GLIBC_TUNABLES=glibc.malloc.hugetlb=1 $binary" duck-both
wrapper "taskset -c 0-7 $binary" duck-onel3
wrapper "taskset -c 0-3,8-11 $binary" duck-splitl3
