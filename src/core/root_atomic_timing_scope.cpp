#include "root4duckdb/core/root_atomic_timing_scope.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"

#include <algorithm>

namespace duckdb::rootlake
{

RootAtomicTimingScope::RootAtomicTimingScope(RootAtomicTimingStage& target, bool enabled)
    : RootAtomicTimingScope(enabled ? &target : nullptr)
{
}

RootAtomicTimingScope::RootAtomicTimingScope(RootAtomicTimingStage* target) : stage(target)
{
    if (stage)
    {
        started_wall = std::chrono::steady_clock::now();
        started_cpu = RootDiagnosticThreadCpuSeconds();
    }
}

RootAtomicTimingScope::~RootAtomicTimingScope() noexcept
{
    if (!stage)
    {
        return;
    }
    const auto elapsed = std::chrono::steady_clock::now() - started_wall;
    const auto wall = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    const auto cpu = std::max(0.0, RootDiagnosticThreadCpuSeconds() - started_cpu);
    stage->wall_ns.fetch_add(static_cast<uint64_t>(wall), std::memory_order_relaxed);
    stage->cpu_ns.fetch_add(static_cast<uint64_t>(cpu * 1e9), std::memory_order_relaxed);
}

} // namespace duckdb::rootlake
