#ifndef ROOT4DUCKDB_CORE_ROOT_DIAGNOSTIC_TYPES_HPP
#define ROOT4DUCKDB_CORE_ROOT_DIAGNOSTIC_TYPES_HPP

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

class TTree;

namespace duckdb::rootlake
{

bool RootDiagnosticEnabled(const char* name);
uint64_t RootDiagnosticTid();
std::optional<uint64_t> RootDiagnosticEventFk();
double RootDiagnosticThreadCpuSeconds();

struct RootDiagnosticStage
{
    double wall_seconds = 0;
    double cpu_seconds = 0;
    uint64_t calls = 0;
};

struct RootAtomicTimingStage final
{
    std::atomic<uint64_t> wall_ns{0};
    std::atomic<uint64_t> cpu_ns{0};
};

} // namespace duckdb::rootlake

#endif
