import sys
root, fault = sys.argv[1], sys.argv[2]
faults = {
    # row number arithmetic: the mask of the place in a segment
    'place_mask': ('src/row_numbers.cpp', '(row_number & (kSegmentRowCount - 1)) * row_width',
                   '(row_number & (kSegmentRowCount / 2 - 1)) * row_width'),
    # a segment is kept although the row does not follow the previous one in memory
    'contiguity': ('src/row_numbers.cpp', 'if (free_count_ == 0 || address != next_address_) {', 'if (free_count_ == 0) {'),
    # the width condition allows one bit too many
    'width': ('src/row_numbers.cpp', 'segment_bits + kRowPlaceBits > kPayloadBits - value_bit_count',
              'segment_bits + kRowPlaceBits > kPayloadBits - value_bit_count + 1'),
    # the row number overlaps the packed values
    'overlap': ('src/row_numbers.cpp', 'return row_number << value_bit_count_;',
                'return row_number << (value_bit_count_ - 1);'),
    # a writing statement gets a row bound
    'writing': ('duckdb_extension/src/column_ranges.cpp', 'if (source != RangeSource::kTablesAndTypes) {',
                'if (source == RangeSource::kTypes) {'),
}
path, before, after = faults[fault]
text = open(f'{root}/{path}').read()
assert text.count(before) == 1, (fault, text.count(before))
open(f'{root}/{path}', 'w').write(text.replace(before, after))
