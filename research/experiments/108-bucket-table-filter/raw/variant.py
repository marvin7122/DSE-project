import sys

# Changes a copy of the current source into the bound variant of E107, which builds the unchained table wherever the
# current source builds the bucket table: variant.py <copy>.
path = sys.argv[1] + "/duckdb_extension/src/join_table.cpp"
old = "        absent_key.has_value()) {\n"
new = "        absent_key.has_value() && duplicate_keys != duplicate_keys) {  // E107 bound: never.\n"
text = open(path).read()
assert text.count(old) == 1
open(path, "w").write(text.replace(old, new))
