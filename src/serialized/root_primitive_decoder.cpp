#include "root4duckdb/serialized/root_primitive_decoder.hpp"

namespace duckdb::rootlake::serialized_codec
{

uint32_t PrimitiveDecoder::Width(SerializedPrimitiveKind kind)
{
    uint32_t width = 0;
    Dispatch(kind, [&](auto tag)
    {
        width = static_cast<uint32_t>(sizeof(Read<decltype(tag)::value>(nullptr)));
        return true;
    });
    return width;
}

} // namespace duckdb::rootlake::serialized_codec
