#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_READER_MODE_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_READER_MODE_HPP

#include <cstdint>
#include <string>

namespace duckdb::rootlake
{

/// Requested basket decoding strategy.
enum class RootReaderMode : uint8_t
{
    AUTO = 0,
    SERIALIZED = 1,
    OBJECT = 2
};

RootReaderMode ParseRootReaderMode(std::string mode);
const char* RootReaderModeName(RootReaderMode mode);

/// Emits one fallback warning per process, schema, path, and reason.
void WarnRootFallbackOnce(const std::string& logical_path,
                          const std::string& schema_fingerprint,
                          const std::string& reason);

} // namespace duckdb::rootlake

#endif
