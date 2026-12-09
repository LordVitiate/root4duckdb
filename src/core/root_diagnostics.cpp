#include "root4duckdb/core/root_diagnostics.hpp"

#include <charconv>
#include <cstring>
#include <cstdlib>
#include <time.h>
#ifdef __linux__
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace duckdb::rootlake
{

bool RootDiagnosticEnabled(const char* name)
{
    const auto* value = std::getenv(name);
    return value && std::strcmp(value, "1") == 0;
}

uint64_t RootDiagnosticTid()
{
#ifdef __linux__
    return static_cast<uint64_t>(::syscall(SYS_gettid));
#else
    return 0;
#endif
}

std::optional<uint64_t> RootDiagnosticEventFk()
{
    static const auto target = []() -> std::optional<uint64_t>
    {
        const auto* value = std::getenv("ROOT4DUCKDB_JOIN_DEBUG_EVENT_FK");
        if (!value || !*value)
        {
            return std::nullopt;
        }
        uint64_t event_fk = 0;
        const auto* end = value + std::strlen(value);
        const auto parsed = std::from_chars(value, end, event_fk);
        if (parsed.ec != std::errc{} || parsed.ptr != end)
        {
            return std::nullopt;
        }
        return event_fk;
    }();
    return target;
}

double RootDiagnosticThreadCpuSeconds()
{
#ifdef CLOCK_THREAD_CPUTIME_ID
    timespec value{};
    if (::clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) == 0)
    {
        return static_cast<double>(value.tv_sec) + static_cast<double>(value.tv_nsec) * 1e-9;
    }
#endif
    return 0;
}

} // namespace duckdb::rootlake
