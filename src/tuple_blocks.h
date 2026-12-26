#ifndef DSE_TUPLE_BLOCKS_H
#define DSE_TUPLE_BLOCKS_H

#include <algorithm>  // std::min
#include <cassert>    // assert
#include <cstddef>    // std::size_t
#include <iterator>   // std::back_inserter
#include <span>       // std::span
#include <utility>    // std::exchange, std::move
#include <vector>     // std::vector

#include "uninitialized_array.h"  // dse::UninitializedArray

namespace dse {

// The largest number of tuples of one range, which is the work that one thread takes at a time.
inline constexpr std::size_t kTuplesPerRange = 4096;

//______________________________________________________________________________________________________________________
// Return the elements of all `blocks`, in their order, as ranges of at most `kTuplesPerRange` elements. No range is
// empty. The ranges refer to the memory of the blocks.
template <typename Element>
[[nodiscard]] std::vector<std::span<Element>> split_into_ranges(std::span<const std::span<Element>> blocks) {
  std::vector<std::span<Element>> ranges{};
  for (std::span<Element> remaining_elements : blocks) {
    while (!remaining_elements.empty()) {
      const std::size_t element_count = std::min(remaining_elements.size(), kTuplesPerRange);
      ranges.push_back(remaining_elements.first(element_count));
      remaining_elements = remaining_elements.subspan(element_count);
    }
  }
  return ranges;
}

// Represents an owned block of tuples with a fixed capacity. The first `tuple_count_` places are in use.
// A moved-from block holds no tuples and may only be destroyed or assigned to.
template <typename Tuple>
class TupleBlock {
 private:
  UninitializedArray<Tuple> places_;  // The places; a block of at least 2 MiB lies on huge pages (E004).
  std::size_t capacity_;              // The number of places.
  std::size_t tuple_count_{0};        // The number of places in use, at most `capacity_`.

 public:
  //______________________________________________________________________________________
  // Construct an empty block with room for `capacity` tuples. Requires: `capacity` is not 0.
  explicit TupleBlock(std::size_t capacity) : places_{capacity}, capacity_{capacity} {
    assert(capacity > 0 && "A block needs room for at least one tuple.");
  }

  ~TupleBlock() = default;  // DESTRUCTOR

  TupleBlock(const TupleBlock&) = delete;             // COPY-CONSTRUCTOR
  TupleBlock& operator=(const TupleBlock&) = delete;  // COPY-ASSIGNMENT

  TupleBlock(TupleBlock&& other) noexcept  // MOVE-CONSTRUCTOR
      : places_{std::move(other.places_)},
        capacity_{std::exchange(other.capacity_, 0)},
        tuple_count_{std::exchange(other.tuple_count_, 0)} {}

  TupleBlock& operator=(TupleBlock&& other) noexcept {  // MOVE-ASSIGNMENT
    places_ = std::move(other.places_);
    capacity_ = std::exchange(other.capacity_, 0);
    tuple_count_ = std::exchange(other.tuple_count_, 0);
    return *this;
  }

  //______________________________________________________________________________________
  // Return the number of tuples that still fit into the block.
  [[nodiscard]] std::size_t get_free_count() const { return capacity_ - tuple_count_; }

  //______________________________________________________________________________________
  // Return the number of places.
  [[nodiscard]] std::size_t get_capacity() const { return capacity_; }

  //______________________________________________________________________________________
  // Return the next `tuple_count` places, which the caller must write before anyone reads them.
  // Requires: they fit into the block.
  [[nodiscard]] std::span<Tuple> append(std::size_t tuple_count) {
    assert(tuple_count <= get_free_count() && "The tuples do not fit into the rest of the block.");
    const std::size_t first_tuple = std::exchange(tuple_count_, tuple_count_ + tuple_count);
    return places_.get_elements().subspan(first_tuple, tuple_count);
  }

  //______________________________________________________________________________________
  // Return the tuples of the block for writing.
  [[nodiscard]] std::span<Tuple> get_tuples() { return places_.get_elements().first(tuple_count_); }

  //______________________________________________________________________________________
  // Return the tuples of the block for reading.
  [[nodiscard]] std::span<const Tuple> get_tuples() const { return places_.get_elements().first(tuple_count_); }
};

// Represents a list of tuple blocks that grows: small blocks first, then blocks of one huge page.
//
// Optimization E094: the tuples of a large build side lie on huge pages, so that the kernel hands out their memory with
// one page fault per 2 MiB instead of one per 4 KiB. A small build side uses only small blocks.
// Source: Birler et al., Section 3.3.1 (huge pages); madvise(2), `MADV_HUGEPAGE`.
// Evidence: research/experiments/094-block-memory/.
template <typename Tuple>
class TupleBlocks {
 public:
  static constexpr std::size_t kSmallBlockTuples = 4096;  // The capacity of the first blocks.
  // The capacity of the later blocks: one huge page.
  static constexpr std::size_t kLargeBlockTuples = (std::size_t{2} << 20U) / sizeof(Tuple);
  // The blocks are large once the earlier ones have room for this many tuples, which are 1 MiB.
  static constexpr std::size_t kTuplesInSmallBlocks = (std::size_t{1} << 20U) / sizeof(Tuple);

  // Represents the places that `append` hands out.
  struct AppendedTuples {
    std::span<Tuple> tuples{};        // The places for the new tuples.
    std::size_t block_index{};        // The block that holds them.
    std::size_t first_tuple_index{};  // The place of the first one in that block.
  };

 private:
  std::vector<TupleBlock<Tuple>> blocks_{};  // Only the last block gets new tuples.
  std::size_t capacity_{0};                  // The number of places of all blocks.

  //______________________________________________________________________________________
  // Append an empty block, small or large by the number of places so far.
  void add_block() {
    const std::size_t block_capacity = capacity_ < kTuplesInSmallBlocks ? kSmallBlockTuples : kLargeBlockTuples;
    blocks_.emplace_back(block_capacity);
    capacity_ += block_capacity;
  }

  //______________________________________________________________________________________
  // Return the places for `tuple_count` new tuples in the last block, after adding a block if they do not fit.
  [[nodiscard]] AppendedTuples append_to_last_block(std::size_t tuple_count) {
    if (blocks_.empty() || blocks_.back().get_free_count() < tuple_count) {
      add_block();
    }
    const std::size_t first_tuple_index = blocks_.back().get_tuples().size();
    return AppendedTuples{.tuples = blocks_.back().append(tuple_count),
                          .block_index = blocks_.size() - 1,
                          .first_tuple_index = first_tuple_index};
  }

  //______________________________________________________________________________________
  // Move the blocks of `other` behind the own ones.
  void move_blocks_from(TupleBlocks& other) {
    std::ranges::move(other.blocks_, std::back_inserter(blocks_));
    capacity_ += std::exchange(other.capacity_, 0);
    other.blocks_.clear();
  }

  //______________________________________________________________________________________
  // Return the tuples of every block for writing.
  [[nodiscard]] std::vector<std::span<Tuple>> view_blocks() {
    std::vector<std::span<Tuple>> views{};
    views.reserve(blocks_.size());
    for (TupleBlock<Tuple>& block : blocks_) {
      views.push_back(block.get_tuples());
    }
    return views;
  }

  //______________________________________________________________________________________
  // Return the tuples of every block for reading.
  [[nodiscard]] std::vector<std::span<const Tuple>> view_blocks() const {
    std::vector<std::span<const Tuple>> views{};
    views.reserve(blocks_.size());
    for (const TupleBlock<Tuple>& block : blocks_) {
      views.push_back(block.get_tuples());
    }
    return views;
  }

  //______________________________________________________________________________________
  // Free the memory of block `block_index`.
  void free_block(std::size_t block_index) {
    assert(block_index < blocks_.size() && "There is no block with this index.");
    const TupleBlock<Tuple> freed_block{std::move(blocks_[block_index])};
  }

  //______________________________________________________________________________________
  // Return the number of blocks.
  [[nodiscard]] std::size_t count_blocks() const { return blocks_.size(); }

 public:
  //______________________________________________________________________________________
  // Return the places for `tuple_count` new tuples, which the caller must write before anyone reads them. The places
  // lie in one block. Requires: `tuple_count` is at most `kSmallBlockTuples`.
  [[nodiscard]] AppendedTuples append(std::size_t tuple_count) {
    assert(tuple_count <= kSmallBlockTuples && "The tuples of one call must fit into the smallest block.");
    return append_to_last_block(tuple_count);
  }

  //______________________________________________________________________________________
  // Move the blocks of `other` behind the own ones, so that block `b` of `other` gets the index `get_block_count() +
  // b`. `other` is empty afterwards.
  void take_blocks_of(TupleBlocks& other) { move_blocks_from(other); }

  //______________________________________________________________________________________
  // Return the number of blocks.
  [[nodiscard]] std::size_t get_block_count() const { return count_blocks(); }

  //______________________________________________________________________________________
  // Return the number of tuples in all blocks.
  [[nodiscard]] std::size_t count_tuples() const {
    std::size_t tuple_count = 0;
    for (const std::span<const Tuple> tuples : view_blocks()) {
      tuple_count += tuples.size();
    }
    return tuple_count;
  }

  //______________________________________________________________________________________
  // Return the tuples of every block for writing; element `b` holds the tuples of block `b`.
  [[nodiscard]] std::vector<std::span<Tuple>> get_blocks() { return view_blocks(); }

  //______________________________________________________________________________________
  // Return all tuples as ranges of at most `kTuplesPerRange` tuples for reading.
  [[nodiscard]] std::vector<std::span<const Tuple>> get_ranges() const {
    const std::vector<std::span<const Tuple>> views = view_blocks();
    return split_into_ranges(std::span{views});
  }

  //______________________________________________________________________________________
  // Free the memory of block `block_index`; the block then holds no tuples. Calls for different blocks may run at the
  // same time. Requires: `block_index` is below `get_block_count()`.
  void release_block(std::size_t block_index) { free_block(block_index); }
};

}  // namespace dse

#endif  // DSE_TUPLE_BLOCKS_H
