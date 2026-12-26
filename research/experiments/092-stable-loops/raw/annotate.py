# Apply step 1 of E092 to a source tree: annotate.py <tree root>. Fails if a site is missing, unless --optional is given.
import sys
root = sys.argv[1]; optional = '--optional' in sys.argv
A = '[[gnu::always_inline]]'
missing = []
def sub(f, old, new, count=1):
    path = f'{root}/{f}'; s = open(path).read()
    if s.count(old) != count:
        missing.append((f, old, s.count(old))); return
    open(path, 'w').write(s.replace(old, new))
p = 'duckdb_extension/src/physical_unchained_join.cpp'
sub(p, 'const auto read_key = [values](std::size_t value_index) {', f'const auto read_key = [values] {A} (std::size_t value_index) {{')
sub(p, '[&state, absent_key = table.get_absent_key()](std::size_t row_index) {', f'[&state, absent_key = table.get_absent_key()] {A} (std::size_t row_index) {{')
sub(p, 'find_matches([&](std::size_t row_index) {', f'find_matches([&] {A} (std::size_t row_index) {{', 2)
sub(p, '[&state](std::size_t row_index, JoinKey key) {', f'[&state] {A} (std::size_t row_index, JoinKey key) {{')
sub(p, '''const auto append_match = [&state, &match_count, &spans, join_type](const ProbeTuple& probe_tuple,''', f'''const auto append_match = [&state, &match_count, &spans, join_type] {A} (const ProbeTuple& probe_tuple,''')
sub(p, '[&append_match](const ProbeTuple& probe_tuple, const Tuple& build_tuple) {', f'[&append_match] {A} (const ProbeTuple& probe_tuple, const Tuple& build_tuple) {{')
sub(p, '[&part, &key_count, key_list](std::size_t row_index, JoinKey key) {', f'[&part, &key_count, key_list] {A} (std::size_t row_index, JoinKey key) {{')

u = 'src/unchained_hash_table.h'
sub(u, '  [[nodiscard]] std::size_t get_slot_index(KeyHash hash) const {', f'  {A} [[nodiscard]] std::size_t get_slot_index(KeyHash hash) const {{')
sub(u, '  [[nodiscard]] DirectoryEntry get_slot_entry(KeyHash hash) const {', f'  {A} [[nodiscard]] DirectoryEntry get_slot_entry(KeyHash hash) const {{')
sub(u, '  [[nodiscard]] std::span<const Tuple> get_slot_tuples(KeyHash hash) const {', f'  {A} [[nodiscard]] std::span<const Tuple> get_slot_tuples(KeyHash hash) const {{')
sub(u, '    [[nodiscard]] bool could_contain(BloomTag tag) const {', f'    {A} [[nodiscard]] bool could_contain(BloomTag tag) const {{')
sub(u, '''  std::size_t visit_candidate_slots(std::span<const ProbeElement>''', f'''  {A} std::size_t visit_candidate_slots(std::span<const ProbeElement>''')
sub(u, '''  std::size_t for_each_tuple_match_batched(std::span<const ProbeTuple>''', f'''  {A} std::size_t for_each_tuple_match_batched(std::span<const ProbeTuple>''')
sub(u, '''        probe_tuples, [](const ProbeTuple& probe_tuple) { return probe_tuple.key; },
        [&on_match, probe_tuples](std::size_t''', f'''        probe_tuples, [] {A} (const ProbeTuple& probe_tuple) {{ return probe_tuple.key; }},
        [&on_match, probe_tuples] {A} (std::size_t''')

d = 'src/dense_key_table.h'
sub(d, '  [[nodiscard]] static bool is_present(', f'  {A} [[nodiscard]] static bool is_present(')
sub(d, '  [[nodiscard]] static std::uint32_t compute_rank(', f'  {A} [[nodiscard]] static std::uint32_t compute_rank(')
sub(d, '  std::size_t find_present_keys(', f'  {A} std::size_t find_present_keys(')
sub(d, 'const auto collect_ranks = [&](auto find_rank) {', f'const auto collect_ranks = [&] {A} (auto find_rank) {{')
sub(d, 'return collect_ranks([key_span](std::uint64_t', f'return collect_ranks([key_span] {A} (std::uint64_t')
sub(d, 'return collect_ranks([key_span, blocks = blocks_.get_elements()](std::uint64_t', f'return collect_ranks([key_span, blocks = blocks_.get_elements()] {A} (std::uint64_t')
sub(d, '  std::size_t find_unique_matches(', f'  {A} std::size_t find_unique_matches(')
sub(d, '  void for_each_match_batched(', f'  {A} void for_each_match_batched(')

b = 'src/bucket_table.h'
sub(b, '  [[nodiscard]] std::size_t get_first_bucket(', f'  {A} [[nodiscard]] std::size_t get_first_bucket(')
sub(b, '  [[nodiscard]] std::size_t get_next_bucket(', f'  {A} [[nodiscard]] std::size_t get_next_bucket(')
sub(b, '  [[nodiscard]] static unsigned find_places(', f'  {A} [[nodiscard]] static unsigned find_places(')
sub(b, '  std::size_t find_unique_matches(', f'  {A} std::size_t find_unique_matches(')

sub('src/key_hash.h', 'inline KeyHash compute_key_hash(JoinKey key) {', f'{A} inline KeyHash compute_key_hash(JoinKey key) {{')
k = 'duckdb_extension/src/key_packing.h'
sub(k, '  [[nodiscard]] JoinKey get_key_or(', f'  {A} [[nodiscard]] JoinKey get_key_or(')
sub('src/join_tuple.h', '''namespace dse {

''', '''namespace dse {

// Convention (E092): `[[gnu::always_inline]]` marks a function or lambda that runs once per key or per match, and the
// loop over one chunk that calls it. GCC then inlines them whatever else the file contains; without the mark, an
// unrelated change moved single joins by 15 %. A lambda takes the mark before its parameter list.
// Evidence: research/experiments/092-stable-loops/.

''')
for m in missing: print('missing:', m)
sys.exit(1 if missing and not optional else 0)
