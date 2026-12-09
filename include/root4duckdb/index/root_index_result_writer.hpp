#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_RESULT_WRITER_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_RESULT_WRITER_HPP

#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake
{

class RootIndexResultWriter final
{
  public:
    void Write(TableFunctionInput& input, DataChunk& output) const;
};

} // namespace duckdb::rootlake

#endif
