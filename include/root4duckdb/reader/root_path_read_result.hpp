#ifndef ROOT4DUCKDB_READER_ROOT_PATH_READ_RESULT_HPP
#define ROOT4DUCKDB_READER_ROOT_PATH_READ_RESULT_HPP

#include <cstdint>

namespace duckdb::rootlake
{

enum class RootPathReadRoute : uint8_t
{
    NOT_ATTEMPTED = 0,
    SERIALIZED = 1,
    OBJECT_FALLBACK = 2
};

/// Mutually exclusive routing result of one serialized read attempt.
struct RootPathReadResult
{
    RootPathReadRoute route = RootPathReadRoute::NOT_ATTEMPTED;
    bool attempt_decoded = false;

    [[nodiscard]] bool Decoded() const noexcept;
    [[nodiscard]] bool Serialized() const noexcept;
    [[nodiscard]] bool FallbackActivated() const noexcept;
};

} // namespace duckdb::rootlake

#endif
