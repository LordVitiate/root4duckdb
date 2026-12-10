#ifndef ROOT4DUCKDB_GRAPH_GRAPH_SELECTION_KEY_HPP
#define ROOT4DUCKDB_GRAPH_GRAPH_SELECTION_KEY_HPP

#include "duckdb/common/types/value.hpp"

namespace duckdb::rootlake::graph
{
struct GraphSelectionKey
{
    idx_t build_index;
    idx_t probe_position;
    column_t source_column;
    LogicalType type;
    LogicalType storage_type;
    bool preserve_cast_errors = false;
    bool null_equal = false;
    Value compression_offset = Value();
    Value compression_upper = Value();
};
using GraphKeyRows = vector<vector<Value>>;
}

#endif
