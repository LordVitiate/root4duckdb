#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_EXECUTOR_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_EXECUTOR_HPP

#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake
{

struct DatasetGlobalState;

class DatasetScanExecutor final
{
  public:
    static void Scan(ClientContext& context, TableFunctionInput& input, DataChunk& output);
    static double Progress(const GlobalTableFunctionState* state);
};

} // namespace duckdb::rootlake

#endif
