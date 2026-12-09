#include "root4duckdb/aggregate/root_aggregate_buffer.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/vector/flat_vector.hpp"

#include <cstddef>
#include <limits>
#include <utility>

namespace duckdb::rootlake
{

idx_t RootAggregateBuffer::StateStride(const BoundAggregateExpression& aggregate)
{
    constexpr idx_t alignment = alignof(std::max_align_t);
    const idx_t size = aggregate.Function().GetStateSize(aggregate.BindInfo().get());
    if (!size || size > std::numeric_limits<idx_t>::max() - alignment)
    {
        throw InternalException("Invalid ROOT structural aggregate state size");
    }
    return ((size + alignment - 1) / alignment) * alignment;
}

RootAggregateBuffer::RootAggregateBuffer(const BoundAggregateExpression& aggregate)
    : function(aggregate.Function()), bind_data(aggregate.BindInfo() ? aggregate.BindInfo()->Copy() : nullptr),
      pointers(LogicalType::POINTER)
{
    const auto stride = StateStride(aggregate);
    if (stride > std::numeric_limits<std::size_t>::max() / slots.size())
    {
        throw InternalException("ROOT structural aggregate state allocation exceeds address space");
    }
    storage = std::make_unique<data_t[]>(static_cast<std::size_t>(stride) * slots.size());
    for (idx_t i = 0; i < slots.size(); ++i)
    {
        slots[i] = storage.get() + i * stride;
    }
}

void RootAggregateBuffer::Initialize(idx_t first, idx_t count)
{
    if (count)
    {
        AggregateStateInput input(function, bind_data.get());
        function.GetStateInitCallback()(input, slots.data() + first, count);
    }
}

void RootAggregateBuffer::Update(Vector* arguments, idx_t argument_count, idx_t count, const idx_t* row_slots,
                                 const SelectionVector* selection, ArenaAllocator& allocator)
{
    if (!count)
    {
        return;
    }
    auto writer = FlatVector::Writer<uintptr_t>(pointers, count);
    for (idx_t i = 0; i < count; ++i)
    {
        const auto row = selection ? selection->get_index(i) : i;
        writer.WriteValue(reinterpret_cast<uintptr_t>(slots[row_slots[row]]));
    }
    AggregateInputData input(function, bind_data.get(), allocator);
    function.GetStateUpdateCallback()(arguments, input, argument_count, pointers, count);
}

void RootAggregateBuffer::Finalize(Vector& output, idx_t count, ArenaAllocator& allocator)
{
    auto writer = FlatVector::Writer<uintptr_t>(pointers, count);
    for (idx_t i = 0; i < count; ++i)
    {
        writer.WriteValue(reinterpret_cast<uintptr_t>(slots[i]));
    }
    AggregateFinalizeInputData input(function, bind_data.get(), allocator);
    function.GetStateFinalizeCallback()(pointers, input, output, count, 0);
    FlatVector::SetSize(output, count);
}

void RootAggregateBuffer::Retain(idx_t slot)
{
    std::swap(slots[0], slots[slot]);
}

} // namespace duckdb::rootlake
