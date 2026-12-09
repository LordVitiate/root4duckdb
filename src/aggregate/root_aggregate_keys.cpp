#include "root4duckdb/aggregate/root_aggregate_keys.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/common/vector/flat_vector.hpp"

#include <cstring>

namespace duckdb::rootlake
{

RootAggregateKeys::Column::Column(const LogicalType& type_p)
    : type(type_p), width(GetTypeIdSize(type.InternalType()))
{
    if (type != LogicalType::UBIGINT && type != LogicalType::INTEGER)
    {
        throw InternalException("Invalid ROOT structural key type");
    }
    values.resize(width * (STANDARD_VECTOR_SIZE + 1));
}

void RootAggregateKeys::Column::Prepare(const Vector& input)
{
    if (input.GetType() != type)
    {
        throw InternalException("ROOT structural key type changed during execution");
    }
    format = UnifiedVectorFormat();
    input.ToUnifiedFormat(format);
}

const_data_ptr_t RootAggregateKeys::Column::Row(idx_t row) const
{
    const auto index = format.sel->get_index(row);
    if (!format.validity.RowIsValid(index))
    {
        throw InternalException("ROOT structural aggregate received a NULL structural key");
    }
    return format.data + index * width;
}

data_ptr_t RootAggregateKeys::Column::Slot(idx_t slot)
{
    return values.data() + slot * width;
}

const_data_ptr_t RootAggregateKeys::Column::Slot(idx_t slot) const
{
    return values.data() + slot * width;
}

RootAggregateKeys::RootAggregateKeys(const vector<LogicalType>& input_types, idx_t count)
{
    if (!count || count > input_types.size())
    {
        throw InternalException("Invalid ROOT structural aggregate key layout");
    }
    columns.reserve(count);
    for (idx_t i = 0; i < count; ++i)
    {
        columns.emplace_back(input_types[i]);
    }
}

idx_t RootAggregateKeys::Consume(DataChunk& input, bool carried, std::array<idx_t, STANDARD_VECTOR_SIZE>& row_slots)
{
    if (input.size() > row_slots.size() || input.ColumnCount() < columns.size())
    {
        throw InternalException("Invalid ROOT structural aggregate input vector");
    }
    for (idx_t i = 0; i < columns.size(); ++i)
    {
        columns[i].Prepare(input.data[i]);
    }
    idx_t groups = carried ? 1 : 0;
    for (idx_t row = 0; row < input.size(); ++row)
    {
        bool boundary = groups == 0;
        for (auto& column : columns)
        {
            column.current = column.Row(row);
            if (!boundary && std::memcmp(column.Slot(groups - 1), column.current, column.width) != 0)
            {
                boundary = true;
            }
        }
        if (boundary)
        {
            for (auto& column : columns)
            {
                std::memcpy(column.Slot(groups), column.current, column.width);
            }
            ++groups;
        }
        row_slots[row] = groups - 1;
    }
    return groups;
}

void RootAggregateKeys::Emit(DataChunk& output, idx_t count) const
{
    for (idx_t i = 0; i < columns.size(); ++i)
    {
        const auto& column = columns[i];
        auto& result = output.data[i];
        FlatVector::SetSize(result, count);
        FlatVector::ValidityMutable(result).SetAllValid(count);
        std::memcpy(FlatVector::GetDataMutable(result), column.values.data(), count * column.width);
    }
}

void RootAggregateKeys::Retain(idx_t slot)
{
    if (slot != 0)
    {
        for (auto& column : columns)
        {
            std::memcpy(column.Slot(0), column.Slot(slot), column.width);
        }
    }
}

idx_t RootAggregateKeys::Size() const
{
    return columns.size();
}

} // namespace duckdb::rootlake
