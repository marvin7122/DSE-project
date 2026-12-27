#!/usr/bin/env bash
# E104: addresses of hot functions per binary, and the instructions of functions without the addresses in them.
cd ~/autoresearch/duckdb
functions=(
  'PhysicalUnchainedJoin<dse::SizedBuildTuple<16ul, dse::JoinKey> >::ExecuteInternal'
  'PhysicalUnchainedJoin<dse::SizedBuildTuple<16ul, dse::JoinKey> >::Sink'
  'dse::read_packed_values('
  'duckdb::LengthFun::GetFunctions'
  'duckdb::TupleDataCollection::Gather('
)
for name in e104-old{1,2,3,4,5} e104-new{1,2,3,4,5}; do
  nm -C bin/$name > /tmp/e104-nm.txt
  for function in "${functions[@]}"; do
    line=$(grep -F "$function" /tmp/e104-nm.txt | grep -E ' [tTwW] ' | grep -v '\.cold' | head -1)
    address=${line%% *}; symbol=${line#* * }
    [ -n "$line" ] || { echo "$name|$function|missing"; continue; }
    # The bytes of the function from its address to the next one, without operands that are addresses.
    body=$(objdump -d --no-show-raw-insn --start-address=0x$address --stop-address=0x$(awk -v a=$address '("x" $1) > ("x" a) && $2 ~ /[tTwW]/ { print $1 }' <(sort /tmp/e104-nm.txt) | head -1) bin/$name |
      awk -F'\t' '/^ *[0-9a-f]+:/ { print $2 }' | sed -E 's/#.*//; s/<[^>]*>//g; s/\b[0-9a-f]{5,}\b/A/g; s/-?0x[0-9a-f]+\(%rip\)/R(%rip)/g' | md5sum | cut -c1-12)
    echo "$name|$function|$address|$((16#$address % 64))|$((16#$address % 4096))|$body"
  done
done
rm -f /tmp/e104-nm.txt
