#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_EXECUTOR_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_EXECUTOR_HPP

#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake::direct
{

class RootScanExecutor final
{
  public:
    static void Execute(ClientContext& context, TableFunctionInput& data_p, DataChunk& output);
    static double Progress(const GlobalTableFunctionState* state);
};

} // namespace duckdb::rootlake::direct

#endif
