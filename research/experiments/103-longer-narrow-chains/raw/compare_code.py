import collections
import re
import subprocess
import sys

# compare_code.py <binary A> <binary B>: compare the machine code of every function of the join and its tables.
# Addresses, jump targets and offsets to global data are removed, so that only the instructions count.
WANTED = re.compile(r"dse::|duckdb::PhysicalUnchainedJoin")


def functions(path):
    text = subprocess.run(["objdump", "-d", "-C", "--no-show-raw-insn", path], capture_output=True, text=True, check=True)
    result = collections.defaultdict(list)
    body = None
    for line in text.stdout.split("\n"):
        header = re.match(r"^[0-9a-f]+ <(.*)>:$", line)
        if header:
            body = None
            if WANTED.search(header[1]):
                body = []
                result[header[1]].append(body)
            continue
        if body is None or ":\t" not in line:
            continue
        instruction = re.sub(r"\s+# [0-9a-f]+ .*$", "", line.split(":\t", 1)[1]).strip()
        instruction = re.sub(r"-?0x[0-9a-f]+\(%rip\)", "X(%rip)", instruction)
        instruction = re.sub(r"\b[0-9a-f]+ <(.*?)(\+0x[0-9a-f]+)?>$", r"<\1>", instruction)
        if not re.match(r"(nop|data16|cs nop|xchg +%ax,%ax)", instruction):
            body.append(instruction)
    return {name: sorted("\n".join(b) for b in bodies) for name, bodies in result.items()}


a, b = functions(sys.argv[1]), functions(sys.argv[2])
differing = sorted(name for name in a.keys() | b.keys() if a.get(name) != b.get(name))


def short(name):
    name = re.sub(r"dse::SizedBuildTuple<(\d+)ul, dse::JoinKey>", r"Tuple\1", name)
    return name.replace("dse::", "")[:200]


print(f"functions compared: {len(a.keys() | b.keys())}, differing: {len(differing)}")
for name in differing:
    print("  differs:", short(name), "instructions", [len(x.splitlines()) for x in a.get(name, [])], "->", [len(x.splitlines()) for x in b.get(name, [])])
for name in sorted(a.keys()):
    if re.search(r"BasicBucketTable|find_unique_matches", name):
        print("  same  " if a.get(name) == b.get(name) else "  DIFFER", short(name))
