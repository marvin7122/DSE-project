# DSE WS26  developer journal

2026-12-13
I am overwhelmed.
That is why I will start small, reread the paper and note things here

Simple, efficient, and Robust Hash Tables for Join Processing

- A hash table optimized for join processing should be 
  - efficient with memory and cache usage (TODO: measurement setup to measure cache and memory usage)
  - efficient in executed CPU instructions (TODO: measurement setup to "count" CPU instructions)
  - highly scalable for parallel execution (TODO: how does one even properly implement parallel stuff?)
  - robust against a wide variety of data distribtions (TODO: maybe as a milestone a data distribution generator?)

- These high-level criteria are often in conflict with each other.
  - memory could be traded for CPU cycles by adjusting the load factor of the hash table (TODO: what exactly is the load factor of a hash table again?)
  - data placement could be optimized, but at the cost of intricate locking techniques (TODO: how does one optimize data placement?) 

- the hash table combines the following techniques:
  - build side partitioning (TODO: what is that exactly?)
  - adjacency array layout (TODO: what is that exactly?)
  - pipelined probes (TODO: how to do this?)
  - bloom filters (TODO: maybe as a milestone? but definetively needs a review)
  - software write combine buffer (TODO: what is this? how does this work?)

- hashing with open addressing (TODO: maybe build this as a milestone & to compare)
  - are there well known implemenations for this I can use to compare?

- hashing with chaining (TODO: maybe build this as a milestone & to compare)
  - are there well known implemenations for this I can use to compare?

- unchained hash table layout:
  - hashing with chaining, but use a "dense adjacency array for collision resolution" (TODO: ???)
  - the tuples are stored in a contiguous buffer according to their hash prefixes.
  -> the tuples are stored in the same order as the pointers in the directory
  - adjacent directory entries give the range of tuples with the same hash prefix, and one can perform a sequential scan to access those tuples.
  - compared to chained hash tables, eliminates costly "pointer chasing" (TODO: what is this, exactly?)
  - Unlike open addressing schemes, the entries in the directory only reference the buckets with the values, and duplicates do not propagate to neighboring entries.

- joins are typically selective, thus only a fractoin of tuples on the probe side are passed on. 
  - crucial to eliminate tuples w/o a join partner efficiently and early on 
  - use a "register blocked bloom filter" (TODO: what is this?) in every slot in the directory to probabilistically discard tuples that definetively don't have a join partner. 
  - "Since current systems only use 2^48 bytes of address space, the upper 16 bits of the ptr are unused and we can use these to store the filter" (TODO: ???) 
  - review this technique? I dont know what they are talking about in the prev bullet point. The paper links the morsel-driven parallelism paper here. 

- since probe side can be orders of magnitude larger than the build side, optimizing hash table lookups and the per-tuple work is paramount. 

- Due to join selectivity, the hottest path during join processing is filtering out non-matching tuples that do not find a join partner. 
  - "for filtering, we use a per-slot register blocked bloom filters with 16 bits" (TODO: read the cited papres here)
  - "To achieve a low false positive rate, we set 4 bits for each tuple in the slot, which allows us to discard probe tuples where any of the corresponding bits in the filter are not set." (TODO: ???)

- "Our implementation uses an optimization to calculate and subsequently test all four bits of the tag at once. 
In a naïve implementation, calculating this tag requires over a dozen instructions to calculate the positions of the bits. To avoid these in the hot path,
we instead use a precomputed lookup table [22] that stores the (16 over 4) = 1820 distinct bit patterns 
and load them in a single instruction.  Note that we pad this lookup table to 211 = 2048 entries with uniformly random sampled tags to be able to calculate an index with a single shift instruction." (TODO: ???)

- "To test if all are set in the Bloom filter, we bitwise complement the filter and bitwise and it with the computed tag. 
This also functions as a null-pointer check and translates to efficient instructions, i.e., on x86 to a single andn." (TODO: ???) 

- "Therefore, this hot path that filters out tuples consists of only five instructions and a branch. Figure 6 shows the logic for this containment check"
