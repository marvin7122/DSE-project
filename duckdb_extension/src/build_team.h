#ifndef DSE_BUILD_TEAM_H
#define DSE_BUILD_TEAM_H

#include <cstddef>  // std::size_t

#include "duckdb.hpp"
#include "worker_team.h"  // dse::WorkerTeam

namespace dse {

//______________________________________________________________________________________________________________________
// Return the team that builds a table of `row_count` rows for a query of `context`: one worker for a small table, or
// else as many as DuckDB has threads, but at most one per processor core.
//
// The threads are the ones of a `WorkerTeam` and not DuckDB's: DuckDB calls `Finalize` on one thread, while its other
// threads wait for the table or work on independent parts of the query.
[[nodiscard]] WorkerTeam make_build_team(duckdb::ClientContext& context, std::size_t row_count);

}  // namespace dse

#endif  // DSE_BUILD_TEAM_H
