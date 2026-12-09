#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_BUFFER_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_BUFFER_HPP

#include "duckdb/planner/expression/bound_aggregate_expression.hpp"
#include "duckdb/common/types/vector.hpp"
#include "duckdb/storage/arena_allocator.hpp"

#include <array>
#include <memory>

namespace duckdb::rootlake
{

class RootAggregateBuffer final
{
  public:
    explicit RootAggregateBuffer(const BoundAggregateExpression& aggregate);
    static idx_t StateStride(const BoundAggregateExpression& aggregate);
    void Initialize(idx_t first, idx_t count);
    void Update(Vector* arguments, idx_t argument_count, idx_t count, const idx_t* row_slots,
                const SelectionVector* selection, ArenaAllocator& allocator);
    void Finalize(Vector& output, idx_t count, ArenaAllocator& allocator);
    void Retain(idx_t slot);

  private:
    BoundAggregateFunction function;
    unique_ptr<FunctionData> bind_data;
    std::unique_ptr<data_t[]> storage;
    std::array<data_ptr_t, STANDARD_VECTOR_SIZE + 1> slots;
    Vector pointers;
};

}

#endif
