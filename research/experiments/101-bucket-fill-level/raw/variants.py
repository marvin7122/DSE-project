import shutil
import sys

# Makes the source of the three variants of E101 from the current source: variants.py <repository> <output directory>.
repository, output = sys.argv[1], sys.argv[2]
old_places = """  // At least a third more places than tuples, so that between 37 and 75 % of the places are used.
  const std::size_t tuple_count = build_side.count_tuples();
  const std::size_t least_place_count = tuple_count + (tuple_count / 3) + 1;
"""
new_places = {
    "fill25": """  // Buckets of two places are at most 25 % full, between 12 and 25 %; the others between 37 and 75 %.
  const std::size_t tuple_count = build_side.count_tuples();
  const std::size_t least_place_count =
      kPlacesPerBucket == 2 ? (4 * tuple_count) + 1 : tuple_count + (tuple_count / 3) + 1;
""",
    "fill50": """  // At least twice as many places as tuples, so that between 25 and 50 % of the places are used.
  const std::size_t tuple_count = build_side.count_tuples();
  const std::size_t least_place_count = (2 * tuple_count) + 1;
""",
}


def substitute(path, old, new):
    text = open(path).read()
    assert text.count(old) == 1, (path, old)
    open(path, "w").write(text.replace(old, new))


for name in ["fill25", "fill50", "chain128"]:
    for directory in ["src", "duckdb_extension"]:
        shutil.copytree(f"{repository}/{directory}", f"{output}/v-{name}/{directory}")
    source = f"{output}/v-{name}/src/bucket_table.cpp"
    if name in new_places:
        substitute(source, old_places, new_places[name])
    else:
        substitute(source, "kLongestChain = 32;", "kLongestChain = 128;")
