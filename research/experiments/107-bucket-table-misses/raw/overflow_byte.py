import random

# E107 outlook: simulates linear probing of buckets with one byte that records which of 8 hash classes passed over a
# full bucket, and counts for absent keys how often the byte stops the search. Nothing of this is built.
BUCKETS = 1 << 18
print("places fill full_buckets buckets_per_miss with_byte one_bucket one_bucket_with_byte stopped_of_the_continuing")
for places in (4, 2):
    for fill in (0.48, 0.65, 0.75):
        random.seed(107)
        used = [0] * BUCKETS
        passed = [0] * BUCKETS
        for _ in range(int(fill * places * BUCKETS)):
            bucket = random.randrange(BUCKETS)
            bit = 1 << random.randrange(8)
            while used[bucket] == places:
                passed[bucket] |= bit
                bucket = (bucket + 1) % BUCKETS
            used[bucket] += 1
        full = [count == places for count in used]
        # Reads of a miss from each start bucket, without the byte: up to the first bucket that is not full.
        run, reads = 0, 0
        for index in range(2 * BUCKETS - 1, -1, -1):
            run = run + 1 if full[index % BUCKETS] else 0
            if index < BUCKETS:
                reads += run + 1
        with_byte, one_with_byte = 0, 0
        for start in range(BUCKETS):
            for klass in range(8):
                bucket, length = start, 1
                while full[bucket] and passed[bucket] >> klass & 1:
                    bucket = (bucket + 1) % BUCKETS
                    length += 1
                with_byte += length
                one_with_byte += length == 1
        full_share = sum(full) / BUCKETS
        one = one_with_byte / (8 * BUCKETS)
        print(places, fill, f"{full_share:.3f} {reads / BUCKETS:.3f} {with_byte / (8 * BUCKETS):.3f} "
              f"{1 - full_share:.3f} {one:.3f} {(one - (1 - full_share)) / full_share:.3f}")
