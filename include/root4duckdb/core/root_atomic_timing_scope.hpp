#ifndef ROOT4DUCKDB_CORE_ROOT_ATOMIC_TIMING_SCOPE_HPP
#define ROOT4DUCKDB_CORE_ROOT_ATOMIC_TIMING_SCOPE_HPP

#include "root4duckdb/core/root_diagnostic_types.hpp"

namespace duckdb::rootlake
{

class RootAtomicTimingScope final
{
  public:
    RootAtomicTimingScope(RootAtomicTimingStage& target, bool enabled);
    explicit RootAtomicTimingScope(RootAtomicTimingStage* target);
    ~RootAtomicTimingScope() noexcept;
    RootAtomicTimingScope(const RootAtomicTimingScope&) = delete;
    RootAtomicTimingScope& operator=(const RootAtomicTimingScope&) = delete;

  private:
    RootAtomicTimingStage* stage;
    std::chrono::steady_clock::time_point started_wall{};
    double started_cpu = 0;
};

} // namespace duckdb::rootlake

#endif
