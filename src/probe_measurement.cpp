#include "probe_measurement.h"

namespace dse {

//______________________________________________________________________________________
void write_csv_fields(std::ostream& output, const ProbeMeasurement& measurement) {
  output << measurement.nanoseconds_per_probe << ',' << measurement.matches_per_probe << ','
         << measurement.cycles_per_probe << ',' << measurement.instructions_per_probe << ','
         << measurement.branch_misses_per_probe << ',' << measurement.last_level_misses_per_probe << ','
         << measurement.level1_data_misses_per_probe;
}

}  // namespace dse
