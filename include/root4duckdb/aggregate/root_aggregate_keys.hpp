#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_KEYS_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_KEYS_HPP

#include "duckdb/common/types/vector.hpp"
#include "duckdb/common/vector/unified_vector_format.hpp"

#include <array>
#include <vector>

namespace duckdb::rootlake
{

class RootAggregateKeys final
{
  public:
    RootAggregateKeys(const vector<LogicalType>& input_types, idx_t count);
    idx_t Consume(DataChunk& input, bool carried, std::array<idx_t, STANDARD_VECTOR_SIZE>& row_slots);
    void Emit(DataChunk& output, idx_t count) const;
    void Retain(idx_t slot);
    idx_t Size() const;

  private:
    struct Column
    {
        explicit Column(const LogicalType& type);
        void Prepare(const Vector& input);
        const_data_ptr_t Row(idx_t row) const;
        data_ptr_t Slot(idx_t slot);
        const_data_ptr_t Slot(idx_t slot) const;

        LogicalType type;
        idx_t width;
        std::vector<data_t> values;
        UnifiedVectorFormat format;
        const_data_ptr_t current = nullptr;
    };

    std::vector<Column> columns;
};

} // namespace duckdb::rootlake

#endif
