#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_BUILD_LOCK_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_BUILD_LOCK_HPP

#include <filesystem>

namespace duckdb::rootlake
{

class RootIndexBuildLock final
{
  public:
    explicit RootIndexBuildLock(const std::filesystem::path& directory);
    ~RootIndexBuildLock() noexcept;

    RootIndexBuildLock(const RootIndexBuildLock&) = delete;
    RootIndexBuildLock& operator=(const RootIndexBuildLock&) = delete;

  private:
    int fd = -1;
};

} // namespace duckdb::rootlake

#endif
