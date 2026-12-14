#ifndef DSE_BLOOM_FILTER_MODEL_H
#define DSE_BLOOM_FILTER_MODEL_H

#include <cstddef>  // std::size_t

namespace dse {

//______________________________________________________________________________________
// Return the expected false-positive rate of the 16-bit per-slot Bloom filter for a probe key without a match, so
// that the analytic curve of Figure 7 can be compared with the rate measured on a real table.
//
// Model (the paper's, Figure 7 caption): the number of tuples in the probed slot follows a Poisson distribution with
// mean `load_factor` (tuples per slot), every tuple sets a tag of `tag_bit_count` bits chosen uniformly from the
// `16 choose tag_bit_count` possible tags, and the filter is the bitwise OR of those tags. A probe key passes if all
// bits of its own uniformly random tag are set in the filter; a slot without tuples rejects every probe.
//
// Computation: the popcount of the filter after `n` tags is a Markov chain. Adding a tag to a filter with `b` set
// bits overlaps `j` of them with hypergeometric probability `C(b, j) * C(16 - b, k - j) / C(16, k)` and leaves
// `b + k - j` set bits. A filter with `b` set bits lets a random tag pass with probability `C(b, k) / C(16, k)`.
// The Poisson sum is cut at 64 tuples per slot, which drops less than `1e-50` of the mass for `load_factor <= 2`.
// Requires: `1 <= tag_bit_count <= 16` and `0 <= load_factor <= 2`.
[[nodiscard]] double compute_expected_false_positive_rate(std::size_t tag_bit_count, double load_factor);

}  // namespace dse

#endif  // DSE_BLOOM_FILTER_MODEL_H
