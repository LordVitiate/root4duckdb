#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_debug_operation_scope.hpp"
#include "root4duckdb/core/root_debug_context.hpp"

#include <atomic>
#include <utility>

namespace duckdb::root_debug_detail
{
namespace
{
std::atomic<uint64_t> operation_sequence{0};
thread_local uint64_t operation_id = 0;
} // namespace

uint64_t CurrentOperationId() noexcept
{
    return operation_id;
}

uint64_t NextOperationId() noexcept
{
    return operation_sequence.fetch_add(1, std::memory_order_relaxed) + 1;
}

void SetOperationId(uint64_t id) noexcept
{
    operation_id = id;
}

} // namespace duckdb::root_debug_detail

namespace duckdb
{
RootDebugOperationScope::RootDebugOperationScope(std::string label_p)
    : previous_id(root_debug_detail::CurrentOperationId()), label(std::move(label_p))
{
    root_debug_detail::SetOperationId(root_debug_detail::NextOperationId());
    RootDebug("OP.ENTER", label);
}

RootDebugOperationScope::~RootDebugOperationScope()
{
    RootDebug("OP.LEAVE", label);
    root_debug_detail::SetOperationId(previous_id);
}

uint64_t RootDebugOperationScope::Id() const
{
    return root_debug_detail::CurrentOperationId();
}

} // namespace duckdb
