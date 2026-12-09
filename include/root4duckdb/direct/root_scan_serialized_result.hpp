#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_SERIALIZED_RESULT_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_SERIALIZED_RESULT_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/reader/root_path_reader.hpp"
#include "root4duckdb/reader/root_read_result.hpp"

#include <cstdint>
#include <vector>

namespace duckdb::rootlake::direct::execution
{

void RecordDirectSerializedCounters(RootScanGlobalState& global, RootSerializedColumnState& column,
                                    const rootlake::RootPathReader& reader);
void MaterializeSerializedResult(RootScanGlobalState& global, const RootScanColumn& column, uint64_t entry,
                                 const rootlake::SerializedReadPlan& plan,
                                 rootlake::RootNumericBuffer& values,
                                 std::vector<int32_t>& flat_indices, rootlake::ReadResult& result);

} // namespace duckdb::rootlake::direct::execution

#endif
