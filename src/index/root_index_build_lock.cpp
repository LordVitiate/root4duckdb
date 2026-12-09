#include "root4duckdb/index/root_index_build_lock.hpp"

#include "root4duckdb/core/root_lake_common.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace duckdb::rootlake
{

RootIndexBuildLock::RootIndexBuildLock(const std::filesystem::path& directory)
{
    const auto path = directory / ".root4duckdb-index.lock";
    fd = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) == 0)
    {
        return;
    }
    if (fd >= 0)
    {
        ::close(fd);
        fd = -1;
    }
    throw IOException("Another ROOT index build owns the output catalog lock: " + path.string());
}

RootIndexBuildLock::~RootIndexBuildLock() noexcept
{
    if (fd >= 0)
    {
        ::flock(fd, LOCK_UN);
        ::close(fd);
    }
}

} // namespace duckdb::rootlake
