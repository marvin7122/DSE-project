import pathlib
import sys

extension = pathlib.Path(sys.argv[1]) / "duckdb_extension" / "src"
fault = sys.argv[2]
faults = {
    "null_check": ("physical_right_join.cpp", "  if (column_format.validity.CanHaveNull()) {\n", "  if (false) {\n"),
    "selection": ("physical_right_join.cpp", "    if (column_format.sel->IsSet()) {\n      fill(", "    if (false) {\n      fill("),
    "carry": ("dense_groups.h", "const std::uint64_t carry = old_low_half + low_summand < old_low_half ? 1 : 0;",
              "const std::uint64_t carry = 0;\n    static_cast<void>(old_low_half);"),
    "race": ("physical_dense_aggregate.cpp", "  if (groups.plain_addition_mutex.has_value()) {\n",
             "  if (std::mutex own_mutex; true) {\n    add_runs(chunk, functions_, runs, LockedAdditions{own_mutex}, groups);\n"
             "  } else if (groups.plain_addition_mutex.has_value()) {\n"),
}
name, old, new = faults[fault]
path = extension / name
text = path.read_text()
assert text.count(old) == 1, fault
path.write_text(text.replace(old, new))
