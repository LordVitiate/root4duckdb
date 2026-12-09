#include "root4duckdb/reader/root_path_read_result.hpp"

namespace duckdb::rootlake
{

bool RootPathReadResult::Decoded() const noexcept
{
    return attempt_decoded;
}

bool RootPathReadResult::Serialized() const noexcept
{
    return route == RootPathReadRoute::SERIALIZED;
}

bool RootPathReadResult::FallbackActivated() const noexcept
{
    return route == RootPathReadRoute::OBJECT_FALLBACK;
}

} // namespace duckdb::rootlake
