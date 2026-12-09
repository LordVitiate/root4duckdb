#ifndef ROOT4DUCKDB_CORE_ROOT_DIAGNOSTIC_SCOPE_HPP
#define ROOT4DUCKDB_CORE_ROOT_DIAGNOSTIC_SCOPE_HPP

#include "root4duckdb/core/root_diagnostic_types.hpp"
#include "root4duckdb/core/root_atomic_timing_scope.hpp"
#include "root4duckdb/core/root_io_diagnostic.hpp"

namespace duckdb::rootlake
{

class RootDiagnosticScope final
{
  public:
    explicit RootDiagnosticScope(RootDiagnosticStage* stage_p);
    ~RootDiagnosticScope();
    RootDiagnosticScope(const RootDiagnosticScope&) = delete;
    RootDiagnosticScope& operator=(const RootDiagnosticScope&) = delete;

  private:
    RootDiagnosticStage* stage;
    std::chrono::steady_clock::time_point started{};
    double cpu_started = 0;
};

} // namespace duckdb::rootlake

#endif
