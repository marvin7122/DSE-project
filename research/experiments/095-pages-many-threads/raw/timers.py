# Measurement only (E095, not committed): timers around Sink, Combine and the steps of Finalize.
import sys, re
p = sys.argv[1]; s = open(p).read()
def put(anchor, text, after=True):
    global s
    assert s.count(anchor) == 1, (anchor, s.count(anchor))
    s = s.replace(anchor, anchor + text if after else text + anchor)
helpers = r'''
long long e095_now(clockid_t clock_id = CLOCK_MONOTONIC) {
  timespec t{};
  clock_gettime(clock_id, &t);
  return t.tv_sec * 1000000000LL + t.tv_nsec;
}
void e095_point(const char* tag) {
  rusage u{};
  getrusage(RUSAGE_SELF, &u);
  std::fprintf(stderr, "E095 %s %lld %ld %ld %ld %ld %ld\n", tag, e095_now(), u.ru_utime.tv_sec * 1000000L + u.ru_utime.tv_usec,
               u.ru_stime.tv_sec * 1000000L + u.ru_stime.tv_usec, u.ru_minflt, u.ru_nvcsw, u.ru_nivcsw);
}
struct E095Part {
  long long first_ns{0};
  long long wall_ns{0};
  long long cpu_ns{0};
  long long rows{0};
};
struct E095Sink {
  E095Part& part;
  long long rows;
  long long wall{e095_now()};
  long long cpu{e095_now(CLOCK_THREAD_CPUTIME_ID)};
  ~E095Sink() {
    if (part.first_ns == 0) part.first_ns = wall;
    part.wall_ns += e095_now() - wall;
    part.cpu_ns += e095_now(CLOCK_THREAD_CPUTIME_ID) - cpu;
    part.rows += rows;
  }
};
'''
put('// Represents the build side after all threads', helpers + '\n', after=False)
put('#include "tuple_blocks.h"' if '#include "tuple_blocks.h"' in s else '#include "tuple_values.h"', '\n#include <sys/resource.h>\n#include <cstdio>\n#include <ctime>')
put('  PackedKeys packed_keys{};  // The keys of the current chunk if there are several key columns.\n', '  E095Part e095{};\n', after=False) if False else None
put('struct BuildPartState : public duckdb::LocalSinkState {\n', '  E095Part e095{};\n')
put('struct BuildSideState : public duckdb::GlobalSinkState {\n', '  long long e095_rows{0};\n  ~BuildSideState() override {\n    if (e095_rows > 1000000) e095_point("destroy");\n  }\n')
put('  auto& part = input.local_state.Cast<BuildPartState<Tuple>>();\n  // Optimization E090', '', after=True)
put('assert(chunk.size() <= part.chunk_keys.size() && "Sink() got a chunk with more rows than STANDARD_VECTOR_SIZE.");\n',
    '  const E095Sink e095_sink{part.e095, static_cast<long long>(chunk.size())};\n')
i = s.index('::Combine(')
j = s.index('  const std::scoped_lock lock{build_side.mutex};\n', i)
s = s[:j] + '''  if (part.e095.rows > 100000) {
    std::fprintf(stderr, "E095P %lld %lld %lld %lld %lld\\n", part.e095.first_ns, e095_now(), part.e095.wall_ns, part.e095.cpu_ns,
                 part.e095.rows);
  }
''' + s[j:]
i = s.index('::Finalize(')
def fin(anchor, text, after=False):
    global s
    j = s.index(anchor, i)
    if after: j += len(anchor)
    s = s[:j] + text + s[j:]
fin('  WorkerTeam team = make_build_team(context, row_count);\n', '  build_side.e095_rows = static_cast<long long>(row_count);\n  const bool e095_big = row_count > 1000000;\n  if (e095_big) e095_point("finalize");\n')
fin('  std::size_t value_index = 0;\n', '  if (e095_big) e095_point("filters");\n')
fin('  build_table(', '  if (e095_big) e095_point("nulls");\n')
fin('  // The workers free the blocks', '  if (e095_big) e095_point("table");\n')
fin('  return row_count == 0 ?', '  if (e095_big) e095_point("released");\n')
open(p, 'w').write(s)
