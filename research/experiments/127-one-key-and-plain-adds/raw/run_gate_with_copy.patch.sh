# Make raw/run_gate_copy.sh from research/run_gate.sh: the environment variable COPY names a byte-identical copy of the
# baseline that every round starts too. Its pairs are not passed to `query_gate more`. The pause between two holds of the
# lock is 5 seconds.
sed -e 's|^      binaries=("$baseline" "${candidates\[(round - 1) % ${#candidates\[@\]}\]}")$|      binaries=("$baseline" "${candidates[(round - 1) % ${#candidates[@]}]}" ${COPY:+"$COPY"})|' \
  -e 's|^      sleep 2$|      sleep 5|' "$1" > "$2"
chmod +x "$2"
