import glob
import os
import shutil

# E111: creates the source copies e111/v-<name> from E108's copies of the baseline and of variant C. Run in
# ~/autoresearch/duckdb. Nothing of this becomes part of the source.
BASE, ADAPTIVE = "e108/v-control", "e108/v-adaptive"


def edit(root, path, old, new):
    text = open(f"{root}/{path}").read()
    assert text.count(old) == 1, (root, path, old, text.count(old))
    open(f"{root}/{path}", "w").write(text.replace(old, new))


def copy(source, name):
    root = f"e111/v-{name}"
    for part in ("src", "duckdb_extension"):
        shutil.copytree(f"{source}/{part}", f"{root}/{part}")
    return root


def add_padding(root, layout):
    # E104: every translation unit starts with unused padding in a code section of its own.
    files = sorted(os.path.relpath(path, root)
                   for pattern in ("duckdb_extension/src/*.cpp", "src/*.cpp") for path in glob.glob(f"{root}/{pattern}"))
    for number, path in enumerate(files, start=1):
        size = 16 * ((37 * layout + 23 * number) % 61 + 1)
        line = f'asm(".pushsection .text.dse_layout_padding_{number},\\"axR\\",@progbits\\n.skip {size}, 0xcc\\n.popsection");\n'
        text = open(f"{root}/{path}").read()
        open(f"{root}/{path}", "w").write(line + text)


def never_test_the_filter(root):
    # The compiler cannot see that the number is 0, so both paths of the probe stay in the code.
    edit(root, "src/adaptive_filter_choice.h", "    const bool filter_pays = ",
         '    std::size_t never = 0;\n    asm volatile("" : "+r"(never));\n    const bool filter_pays = never != 0 && ')


def never_build_the_filter(root):
    edit(root, "src/bucket_table.cpp", "    filters_.add(bucket_index, kBloomTagTable.get_tag(hash));\n", "")
    edit(root, "src/bucket_table.cpp", "  filters_.clear(partition_index * (partition_mask_ + 1), partition_mask_ + 1);\n", "")


def add_timers(root):
    # Time of `build_table` and of `probe_chunk`, printed once per execution of a query with one join.
    header = "duckdb_extension/src/join_table.h"
    edit(root, header, "#include <cstddef>   // std::size_t",
         "#include <atomic>\n#include <chrono>\n#include <cstddef>   // std::size_t\n#include <cstdint>\n#include <cstdio>")
    edit(root, header, "namespace dse {\n", """namespace dse {

struct E111Clock {
  std::atomic<std::uint64_t> build_ns{0}, probe_ns{0}, has_build{0};
  void flush() {
    if (has_build.exchange(0) != 0) {
      std::fprintf(stderr, "E111 build_ns=%llu probe_ns=%llu\\n", static_cast<unsigned long long>(build_ns.exchange(0)),
                   static_cast<unsigned long long>(probe_ns.exchange(0)));
    }
  }
  ~E111Clock() { flush(); }
};
inline E111Clock e111_clock{};
struct E111Timer {
  std::atomic<std::uint64_t>& sum;
  std::chrono::steady_clock::time_point start{std::chrono::steady_clock::now()};
  ~E111Timer() {
    sum += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
  }
};
""")
    edit(root, "duckdb_extension/src/join_table.cpp", "  if (key_range.has_value() && Basic",
         "  e111_clock.flush();\n  e111_clock.has_build = 1;\n  const E111Timer timer{e111_clock.build_ns};\n"
         "  if (key_range.has_value() && Basic")
    join = "duckdb_extension/src/physical_unchained_join.cpp"
    edit(root, join, "  if (has_unique_matches(table, join_type)) {",
         "  const E111Timer timer{e111_clock.probe_ns};\n  if (has_unique_matches(table, join_type)) {")


for layout in (2, 3):
    add_padding(copy(BASE, f"base-l{layout}"), layout)
    add_padding(copy(ADAPTIVE, f"c-l{layout}"), layout)
never_test_the_filter(copy(ADAPTIVE, "built"))
root = copy(ADAPTIVE, "neither")
never_test_the_filter(root)
never_build_the_filter(root)
add_timers(copy(BASE, "t-base"))
add_timers(copy(ADAPTIVE, "t-c"))
for name in ("built", "neither"):
    root = copy(ADAPTIVE, f"t-{name}")
    never_test_the_filter(root)
    if name == "neither":
        never_build_the_filter(root)
    add_timers(root)
