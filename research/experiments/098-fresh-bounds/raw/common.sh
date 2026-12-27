# E098: common part of the measurement scripts: the build lock for the whole run, paths and helpers.
exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9
cd ~/autoresearch/duckdb
r=results/e098; mkdir -p $r
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
binary=$PWD/bin/packed4
quiet() { until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done; echo "start $1 $(date +%T) load $(cut -d' ' -f1-3 /proc/loadavg)"; }
others() { ps -eo user:32,pcpu,comm --sort=-pcpu --no-headers | awk -v me="$(id -un)" '$2 > 20 && $1 != me { print "other process:", $0 }'; }
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
query_of() { $binary -noheader -list $tpch -readonly -c "SELECT query FROM tpch_queries() WHERE query_nr = $1"; }
rotated() { local round=$1; shift; local list=("$@") i; for ((i = 0; i < $#; ++i)); do echo -n "${list[$(((i + round - 1) % ${#list[@]}))]} "; done; }
