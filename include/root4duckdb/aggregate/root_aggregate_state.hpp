#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_STATE_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_STATE_HPP

#include "root4duckdb/aggregate/root_aggregate_buffer.hpp"
#include "root4duckdb/aggregate/root_aggregate_keys.hpp"
#include "duckdb/execution/physical_operator_states.hpp"
#include "duckdb/execution/operator/aggregate/aggregate_object.hpp"

#include <array>
#include <memory>
#include <vector>

namespace duckdb::rootlake
{

class RootAggregateState final : public OperatorState
{
  public:
    RootAggregateState(ClientContext& context, const vector<unique_ptr<Expression>>& aggregates,
                       const vector<LogicalType>& input_types, idx_t key_count);
    void Consume(DataChunk& input, DataChunk& output);
    void Flush(DataChunk& output);

  private:
    void Emit(DataChunk& output, idx_t count);

    const vector<unique_ptr<Expression>>& aggregates;
    ArenaAllocator allocator;
    AggregateFilterDataSet filters;
    std::vector<std::unique_ptr<RootAggregateBuffer>> buffers;
    RootAggregateKeys keys;
    std::array<idx_t, STANDARD_VECTOR_SIZE> row_slots;
    bool carried = false;
};

}

#endif
