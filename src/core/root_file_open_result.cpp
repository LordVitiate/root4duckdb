#include "root4duckdb/core/root_file_open_result.hpp"

namespace duckdb::rootlake
{

RootFileOpenResult::operator bool() const
{
    return file && !file->IsZombie();
}

} // namespace duckdb::rootlake
