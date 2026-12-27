import sys

# Changes a copy of the current source into the variant `narrow128` of E103: variant.py <copy>.
path = sys.argv[1] + "/src/bucket_table.cpp"
old = """  // A longer chain means that the hashes are distributed so unevenly that the probes would be slow.
  constexpr std::size_t kLongestChain = 32;
"""
new = """  // A longer chain means that the hashes are distributed so unevenly that the probes would be slow. With four places
  // per bucket, unique random keys alone make runs of full buckets of more than 32 near 75 % fill: about 85 are
  // expected at 2^30 tuples (research/experiments/101-bucket-fill-level/). Buckets with two places keep the limit of 32.
  constexpr std::size_t kLongestChain = kPlacesPerBucket == 4 ? 128 : 32;
"""
text = open(path).read()
assert text.count(old) == 1
open(path, "w").write(text.replace(old, new))
