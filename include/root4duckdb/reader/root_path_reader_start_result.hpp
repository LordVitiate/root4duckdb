#ifndef ROOT4DUCKDB_READER_ROOT_PATH_READER_START_RESULT_HPP
#define ROOT4DUCKDB_READER_ROOT_PATH_READER_START_RESULT_HPP

#include <cstdint>

namespace duckdb::rootlake
{

enum class RootPathStartRoute : uint8_t
{
    OBJECT_ONLY = 0,
    SERIALIZED = 1,
    OBJECT_FALLBACK = 2
};

/// Mutually exclusive result of starting the serialized reader.
struct RootPathReaderStartResult
{
    RootPathStartRoute route = RootPathStartRoute::OBJECT_ONLY;

    [[nodiscard]] bool SerializedActive() const noexcept;
    [[nodiscard]] bool FallbackActivated() const noexcept;
};

} // namespace duckdb::rootlake

#endif
