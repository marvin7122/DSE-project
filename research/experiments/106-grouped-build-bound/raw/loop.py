# E106: samples of the counting loop by instruction. Usage: loop.py <objdump lines> <perf script ip,sym,symoff> <start address> <all samples>
import collections, re, sys
asm, samples, start, total = sys.argv[1], sys.argv[2], int(sys.argv[3], 16), int(sys.argv[4])
instructions = [(int(l.split(":")[0], 16), l.split(":", 1)[1].strip()) for l in open(asm)]
hits = collections.Counter(start + int(re.search(r"\+0x([0-9a-f]+)\s*$", l)[1], 16) for l in open(samples))
loop = sum(hits.values())
print(f"counting loop: {loop} of {total} samples, {100 * loop / total:.2f} %")
for i, (address, text) in enumerate(instructions):
    if "lock " in text or re.match(r"add +%\w+,[-0-9a-fx]*\(", text):
        share = hits[address] + hits[instructions[i + 1][0]]
        print(f"  {text:45} samples here and on the next instruction: {100 * share / loop:5.1f} % of the loop")
