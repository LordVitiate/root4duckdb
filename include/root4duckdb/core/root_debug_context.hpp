#ifndef ROOT4DUCKDB_CORE_ROOT_DEBUG_CONTEXT_HPP
#define ROOT4DUCKDB_CORE_ROOT_DEBUG_CONTEXT_HPP

#include <cstdint>

namespace duckdb::root_debug_detail
{

uint64_t CurrentOperationId() noexcept;
uint64_t NextOperationId() noexcept;
void SetOperationId(uint64_t id) noexcept;

} // namespace duckdb::root_debug_detail

#endif
