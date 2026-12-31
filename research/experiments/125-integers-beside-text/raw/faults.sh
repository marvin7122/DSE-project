# The deliberate faults of E125: the ones in the row number arithmetic against the unit tests of e125/tree (then the
# source is restored), and two faults in copies of the extension against the comparisons. One hold of the build lock per
# step.
cd ~/autoresearch/duckdb/e125
for fault in place_mask contiguity width overlap; do
  ( flock 9
    cp tree/src/row_numbers.cpp row_numbers.saved
    python3 -I mutate.py tree $fault
    cd tree
    if cmake --build --preset debug > ../fault-$fault.log 2>&1; then
      ctest --preset debug -j 16 -R RowNumbers >> ../fault-$fault.log 2>&1 && echo "$fault: NOT caught" \
        || echo "$fault: caught, failing: $(grep -E '\*\*\*|FAILED' ../fault-$fault.log | grep -oE 'RowNumbers\.[A-Za-z]+' | sort -u | tr '\n' ' ')"
    else
      echo "$fault: the build failed"
    fi
    cp ../row_numbers.saved src/row_numbers.cpp
  ) 9>> "$HOME/autoresearch/dse-build/build.lock"
  sleep 5
done
cd ~/autoresearch/duckdb
source e125/functions.sh
cd ~/autoresearch/duckdb
for fault in writing place_mask; do
  python3 -I e125/mutate.py e125/v-m-$fault $fault
  build m-$fault > e125/fault-build-$fault.log 2>&1 || { echo "$fault: the build failed"; continue; }
  bash e125/compare.sh m-$fault > e125/fault-compare-$fault.log 2>&1
  echo "$fault in the extension:"; head -8 e125/fault-compare-$fault.log | cut -c1-200
done
echo "faults done"
