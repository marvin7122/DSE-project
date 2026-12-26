#!/usr/bin/env bash
# List calls from the join functions of the extension to other functions of dse: calls.sh <binary>. Run it where the binary is.
# Caller and callee names are shortened; each pair is printed once with the number of call sites.
objdump -d --no-show-raw-insn -C "$1" | awk '
  /^[0-9a-f]+ <.*>:$/ { caller = substr($0, index($0, "<") + 1); sub(/>:$/, "", caller); inside = (caller ~ /dse::/); next }
  inside && /\t(call|jmp) / && /<.*dse::.*>$/ { callee = substr($0, index($0, "<") + 1); sub(/>$/, "", callee)
    if (callee != caller && index(callee, caller "+") != 1) print caller "\t" callee }' |
sed -E 's/duckdb:://g; s/\(anonymous namespace\)/anon/g; s/dse::SizedBuildTuple<([0-9]+)ul, dse::JoinKey>/T\1/g; s/dse:://g' |
grep -E "find_unique_matches|find_present|probe_chunk|visit_|for_each|ExecuteInternal|::Sink\(|append_match|find_places" | grep -vE "NarrowJoinKey|Paper|T(64|128|256)[ >]" |
awk -F'\t' '{ a = $1; b = $2; if (length(a) > 110) a = substr(a, 1, 70) "..." substr(a, length(a) - 40); if (length(b) > 150) b = substr(b, 1, 90) "..." substr(b, length(b) - 60); print a "  ->  " b }' | sort | uniq -c
