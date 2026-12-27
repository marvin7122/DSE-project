import sys

# Adds the tests of E101 and the change of the variant `fill50` to a copy of the repository: add_test.py <copy>.
root = sys.argv[1]


def substitute(path, old, new):
    text = open(path).read()
    assert text.count(old) == 1, (path, old)
    open(path, "w").write(text.replace(old, new))


tests = f"{root}/tests/bucket_table_test.cpp"
substitute(tests, "#include <optional>   // std::optional\n", "#include <optional>   // std::optional\n#include <random>     // std::mt19937_64\n")
substitute(tests, """//______________________________________________________________________________________
// Intent: different keys with equal hashes""", """//______________________________________________________________________________________
// Intent: the table is built for hundreds of thousands of unique random keys and finds each of them, also with the
// tuple counts that would fill it the most.
TYPED_TEST(BucketTable, buildsLargeSetsOfRandomKeys) {
  std::mt19937_64 random_generator{1};  // Fixed seed, so that a failure can be reproduced.
  for (const std::size_t tuple_count : {std::size_t{720'720}, std::size_t{786'000}, std::size_t{1'048'575}}) {
    std::vector<TypeParam> tuples = make_tuples<TypeParam>(tuple_count);
    std::vector<JoinKey> probe_keys{};
    probe_keys.reserve(tuple_count);
    for (TypeParam& tuple : tuples) {
      // Even, so that no key is the one that marks free places. 63 random bits do not repeat among so few keys.
      tuple.key = JoinKey{random_generator() << 1U};
      probe_keys.push_back(tuple.key);
    }
    for (const std::size_t partition_count : {std::size_t{16}, std::size_t{256}}) {
      const auto table = try_build<TypeParam>(tuples, PartitionCount::round_up(partition_count), 4);
      ASSERT_TRUE(table.has_value()) << tuple_count << " unique keys in " << partition_count
                                     << " partitions must not be refused.";
      EXPECT_EQ(find_matches(*table, probe_keys).size(), tuple_count);
    }
    tuples.back().key = tuples.front().key;
    EXPECT_FALSE(try_build<TypeParam>(tuples, PartitionCount::round_up(16), 4).has_value())
        << "A truly duplicate key must still be refused.";
  }
}

//______________________________________________________________________________________
// Intent: different keys with equal hashes""")

source = f"{root}/src/bucket_table.cpp"
substitute(source, """  // At least a third more places than tuples, so that between 37 and 75 % of the places are used.
  const std::size_t tuple_count = build_side.count_tuples();
  const std::size_t least_place_count = tuple_count + (tuple_count / 3) + 1;
""", """  // At least twice as many places as tuples, so that at most half of the places are used and chains stay short.
  const std::size_t tuple_count = build_side.count_tuples();
  const std::size_t least_place_count = (2 * tuple_count) + 1;
""")
