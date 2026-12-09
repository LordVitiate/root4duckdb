#ifndef ROOT4DUCKDB_CORE_ROOT_FILE_METADATA_HPP
#define ROOT4DUCKDB_CORE_ROOT_FILE_METADATA_HPP

#include <cstdint>
#include <string>
#include <sys/stat.h>

namespace duckdb::rootlake
{

struct RootSourceIdentity
{
    bool available = false;
    uint64_t size = 0;
    int64_t mtime_ns = 0;
    uint64_t device = 0;
    uint64_t inode = 0;
    int64_t ctime_ns = 0;

    bool operator==(const RootSourceIdentity& other) const;
    bool operator!=(const RootSourceIdentity& other) const;
};

RootSourceIdentity ReadRootSourceIdentity(const std::string& path);
bool LocalFileStat(const std::string& path, struct stat& status);
uint64_t LocalFileSize(const std::string& path);
int64_t LocalMtimeNS(const std::string& path);

} // namespace duckdb::rootlake

#endif
