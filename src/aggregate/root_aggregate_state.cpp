#include "root4duckdb/aggregate/root_aggregate_state.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/storage/buffer_manager.hpp"

namespace duckdb::rootlake
{

RootAggregateState::RootAggregateState(ClientContext& context, const vector<unique_ptr<Expression>>& aggregates_p,
                                       const vector<LogicalType>& input_types, idx_t key_count)
    : aggregates(aggregates_p), allocator(BufferAllocator::Get(context)), keys(input_types, key_count)
{
    vector<AggregateObject> objects;
    for (const auto& expression : aggregates)
    {
        auto& aggregate = expression->Cast<BoundAggregateExpression>();
        objects.emplace_back(aggregate);
        buffers.emplace_back(std::make_unique<RootAggregateBuffer>(aggregate));
    }
    filters.Initialize(context, objects, input_types);
}

void RootAggregateState::Consume(DataChunk& input, DataChunk& output)
{
    if (!input.size())
    {
        output.SetChildCardinality(0);
        return;
    }
    const idx_t initial = carried ? 1 : 0;
    const idx_t groups = keys.Consume(input, carried, row_slots);
    idx_t offset = keys.Size();
    for (idx_t i = 0; i < aggregates.size(); ++i)
    {
        const auto& aggregate = aggregates[i]->Cast<BoundAggregateExpression>();
        auto& buffer = *buffers[i];
        buffer.Initialize(initial, groups - initial);
        const auto arguments = aggregate.GetChildren().size();
        if (offset > input.ColumnCount() || arguments > input.ColumnCount() - offset ||
            (aggregate.GetFilter() && offset + arguments == input.ColumnCount()))
        {
            throw InternalException("Invalid ROOT structural aggregate payload layout");
        }
        DataChunk* payload = &input;
        const SelectionVector* selection = nullptr;
        idx_t count = input.size();
        if (aggregate.GetFilter())
        {
            auto& filter = filters.GetFilterData(i);
            count = filter.ApplyFilter(input);
            payload = &filter.filtered_payload;
            selection = &filter.true_sel;
        }
        buffer.Update(arguments ? &payload->data[offset] : nullptr, arguments, count,
                      row_slots.data(), selection, allocator);
        offset += arguments + (aggregate.GetFilter() ? 1 : 0);
    }

    if (offset != input.ColumnCount())
    {
        throw InternalException("Unexpected ROOT structural aggregate payload columns");
    }
    const idx_t complete = groups - 1;
    Emit(output, complete);
    for (auto& buffer : buffers)
    {
        buffer->Retain(complete);
    }
    keys.Retain(complete);
    carried = true;
    // Only states with a proven fixed native layout may use this reusable arena.
    allocator.Reset();
}

void RootAggregateState::Flush(DataChunk& output)
{
    Emit(output, carried ? 1 : 0);
    carried = false;
    allocator.Reset();
}

void RootAggregateState::Emit(DataChunk& output, idx_t count)
{
    output.SetChildCardinality(count);
    if (!count)
    {
        return;
    }
    keys.Emit(output, count);
    for (idx_t i = 0; i < buffers.size(); ++i)
    {
        buffers[i]->Finalize(output.data[i + keys.Size()], count, allocator);
    }
}

} // namespace duckdb::rootlake
