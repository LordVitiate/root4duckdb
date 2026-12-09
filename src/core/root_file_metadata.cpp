#include "root4duckdb/core/root_file_metadata.hpp"

#include <limits>

namespace duckdb::rootlake
{

bool RootSourceIdentity::operator==(const RootSourceIdentity& other) const
{
    return available == other.available && size == other.size && mtime_ns == other.mtime_ns &&
           device == other.device && inode == other.inode && ctime_ns == other.ctime_ns;
}

bool RootSourceIdentity::operator!=(const RootSourceIdentity& other) const
{
    return !(*this == other);
}

bool LocalFileStat(const std::string& path, struct stat& status)
{
    if (path.find("://") != std::string::npos)
    {
        return false;
    }
    return ::stat(path.c_str(), &status) == 0;
}

namespace
{

bool TimestampNS(int64_t seconds, long nanoseconds, int64_t& result)
{
    constexpr int64_t scale = 1000000000;
    if (nanoseconds < 0 || nanoseconds >= scale ||
        seconds < std::numeric_limits<int64_t>::min() / scale ||
        seconds > std::numeric_limits<int64_t>::max() / scale)
    {
        return false;
    }
    const auto whole = seconds * scale;
    if (whole > std::numeric_limits<int64_t>::max() - nanoseconds)
    {
        return false;
    }
    result = whole + nanoseconds;
    return true;
}

} // namespace

RootSourceIdentity ReadRootSourceIdentity(const std::string& path)
{
    struct stat status{};
    RootSourceIdentity result;
    if (!LocalFileStat(path, status) || status.st_size < 0 || !S_ISREG(status.st_mode))
    {
        return result;
    }
#if defined(__APPLE__)
    const auto mtime = status.st_mtimespec;
    const auto ctime = status.st_ctimespec;
#else
    const auto mtime = status.st_mtim;
    const auto ctime = status.st_ctim;
#endif
    if (!TimestampNS(mtime.tv_sec, mtime.tv_nsec, result.mtime_ns) ||
        !TimestampNS(ctime.tv_sec, ctime.tv_nsec, result.ctime_ns))
    {
        return {};
    }
    result.available = true;
    result.size = static_cast<uint64_t>(status.st_size);
    result.device = static_cast<uint64_t>(status.st_dev);
    result.inode = static_cast<uint64_t>(status.st_ino);
    return result;
}

uint64_t LocalFileSize(const std::string& path)
{
    return ReadRootSourceIdentity(path).size;
}

int64_t LocalMtimeNS(const std::string& path)
{
    return ReadRootSourceIdentity(path).mtime_ns;
}

} // namespace duckdb::rootlake
