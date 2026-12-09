#ifndef ROOT4DUCKDB_READER_ROOT_PRIMITIVE_MEMORY_HPP
#define ROOT4DUCKDB_READER_ROOT_PRIMITIVE_MEMORY_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"

#include <string>

namespace duckdb::rootlake
{

enum class MemoryPrimitiveKind : uint8_t
{
    UNKNOWN, BOOLEAN, INT8, UINT8, INT16, UINT16, INT32, UINT32, LONG, ULONG, INT64, UINT64, FLOAT32, FLOAT64
};

MemoryPrimitiveKind ResolveMemoryPrimitive(const std::string& raw_type);
RootPrimitiveValue ReadPrimitiveValue(void* pointer, MemoryPrimitiveKind kind);
void AppendPrimitiveValue(RootNumericBuffer& output, void* pointer, MemoryPrimitiveKind kind);
double ReadPrimitiveAsDouble(void* pointer, MemoryPrimitiveKind kind);

} // namespace duckdb::rootlake

#endif
