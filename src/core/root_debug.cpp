#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_debug_context.hpp"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <thread>
#include <sys/syscall.h>
#include <unistd.h>

namespace duckdb
{

namespace
{

bool EnvironmentDebugFlag(const char* name)
{
    const char* raw = std::getenv(name);
    if (!raw || !*raw)
    {
        return false;
    }
    std::string value(raw);
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c)
                   {
                       return static_cast<char>(std::tolower(c));
                   });
    return value != "0" && value != "false" && value != "off" && value != "no";
}

bool VerboseStage(const char* stage)
{
    if (!stage)
    {
        return false;
    }
    const std::string name(stage);
    return name == "READ.BEFORE_GET_ENTRY" || name == "READ.AFTER_GET_ENTRY" || name == "VECTOR.CONTIGUOUS" ||
           name == "VECTOR.PROXY" || name == "SERIALIZED.BASKET";
}

std::atomic<uint64_t> debug_sequence{0};

} // namespace

bool RootDebugEnabled()
{
    static const bool enabled = EnvironmentDebugFlag("ROOT4DUCKDB_DEBUG");
    return enabled;
}

bool RootDebugVerboseEnabled()
{
    static const bool enabled = EnvironmentDebugFlag("ROOT4DUCKDB_DEBUG_VERBOSE");
    return enabled;
}

std::string RootPointer(const void* pointer)
{
    std::ostringstream output;
    output << pointer;
    return output.str();
}

void RootDebug(const char* stage, const std::string& message)
{
    if (!RootDebugEnabled() || (VerboseStage(stage) && !RootDebugVerboseEnabled()))
    {
        return;
    }
    const auto sequence = debug_sequence.fetch_add(1, std::memory_order_relaxed) + 1;
    std::ostringstream thread;
    thread << std::this_thread::get_id();
    std::fprintf(stderr, "[ROOT4DUCKDB][seq=%06llu][op=%04llu][tid=%ld][cpp_thread=%s][%s] %s\n",
                 static_cast<unsigned long long>(sequence),
                 static_cast<unsigned long long>(root_debug_detail::CurrentOperationId()),
                 static_cast<long>(syscall(SYS_gettid)), thread.str().c_str(), stage, message.c_str());
    std::fflush(stderr);
}

std::string JoinDebugFields(const std::vector<std::string>& fields)
{
    std::ostringstream out;
    for (size_t i = 0; i < fields.size(); ++i)
    {
        if (i)
        {
            out << '/';
        }
        out << fields[i];
    }
    return out.str();
}

} // namespace duckdb
