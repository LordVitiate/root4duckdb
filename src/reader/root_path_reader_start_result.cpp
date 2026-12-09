#include "root4duckdb/reader/root_path_reader_start_result.hpp"

namespace duckdb::rootlake
{

bool RootPathReaderStartResult::SerializedActive() const noexcept
{
    return route == RootPathStartRoute::SERIALIZED;
}

bool RootPathReaderStartResult::FallbackActivated() const noexcept
{
    return route == RootPathStartRoute::OBJECT_FALLBACK;
}

} // namespace duckdb::rootlake
