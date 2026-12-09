#include "root4duckdb/core/root_diagnostic_scope.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"

namespace duckdb::rootlake
{

RootDiagnosticScope::RootDiagnosticScope(RootDiagnosticStage* stage_p) : stage(stage_p)
{
    if (stage)
    {
        started = std::chrono::steady_clock::now();
        cpu_started = RootDiagnosticThreadCpuSeconds();
    }
}

RootDiagnosticScope::~RootDiagnosticScope()
{
    if (stage)
    {
        stage->wall_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        stage->cpu_seconds += RootDiagnosticThreadCpuSeconds() - cpu_started;
        ++stage->calls;
    }
}

} // namespace duckdb::rootlake
