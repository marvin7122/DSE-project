from math import comb, exp, factorial

# E108: the false-positive rate of a 16-bit filter in which every key sets `k` distinct bits, for a number of keys per
# filter word that is Poisson distributed with mean `mean`: false_positives.py. An absent key passes if all its `k` bits
# are set; inclusion and exclusion over the bits that are not set gives the rate for `j` keys.


def rate(k, mean):
    total = 0.0
    for j in range(60):
        passing = sum((-1) ** i * comb(k, i) * (comb(16 - i, k) / comb(16, k)) ** j for i in range(k + 1))
        total += exp(-mean) * mean ** j / factorial(j) * passing
    return total


print("Filter word per bucket: keys per home bucket = places * fill.")
print("places fill mean " + " ".join(f"k={k}" for k in range(1, 7)))
for places in (4, 2):
    for fill in (0.48, 0.65, 0.75):
        mean = places * fill
        print(places, fill, f"{mean:.2f} " + " ".join(f"{100 * rate(k, mean):.2f}%" for k in range(1, 7)))
print("Unchained directory (Birler et al.): 4 bits, keys per slot = tuples / slots, slots from 1.125 to 2.25 per tuple.")
for mean in (1 / 2.25, 1 / 1.6, 1 / 1.125):
    print(f"keys per slot {mean:.2f}: {100 * rate(4, mean):.2f}%")
print("For comparison, k = 3 positions drawn with replacement (computed from hash bits without a table):")
for places in (4, 2):
    for fill in (0.48, 0.65, 0.75):
        mean = places * fill
        total = 0.0
        for j in range(60):
            passing = sum(share * sum((-1) ** i * comb(d, i) * (1 - i / 16) ** (3 * j) for i in range(d + 1))
                          for d, share in ((1, 16 / 4096), (2, 3 * 16 * 15 / 4096), (3, 16 * 15 * 14 / 4096)))
            total += exp(-mean) * mean ** j / factorial(j) * passing
        print(places, fill, f"{100 * total:.2f}%")
