#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_BINDER_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_BINDER_HPP

#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake
{

class RootIndexBinder final
{
  public:
    unique_ptr<FunctionData> Bind(TableFunctionBindInput& input, vector<LogicalType>& return_types,
                                  vector<string>& return_names) const;
};

} // namespace duckdb::rootlake

#endif
