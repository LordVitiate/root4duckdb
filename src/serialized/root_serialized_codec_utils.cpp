#include "root4duckdb/serialized/root_primitive_decoder.hpp"
#include "root4duckdb/serialized/root_serialized_codec_utils.hpp"

#include <cstring>

namespace duckdb::rootlake::serialized_codec
{

CheckedByteCursor::CheckedByteCursor(const uint8_t* data_p, size_t size_p) noexcept : data(data_p), size(size_p)
{
}

size_t CheckedByteCursor::Offset() const noexcept
{
    return offset;
}

size_t CheckedByteCursor::Remaining() const noexcept
{
    return offset <= size ? size - offset : 0;
}

const uint8_t* CheckedByteCursor::Current() const noexcept
{
    return data && offset <= size ? data + offset : nullptr;
}

bool CheckedByteCursor::Take(size_t requested, const uint8_t*& begin) noexcept
{
    begin = nullptr;
    if (!data || requested > Remaining())
    {
        return false;
    }
    begin = data + offset;
    offset += requested;
    return true;
}

bool CheckedByteCursor::Skip(size_t requested) noexcept
{
    const uint8_t* ignored = nullptr;
    return Take(requested, ignored);
}

bool CheckedByteCursor::ReadU8(uint8_t& value) noexcept
{
    const uint8_t* bytes = nullptr;
    if (!Take(1, bytes) || !bytes)
    {
        return false;
    }
    value = bytes[0];
    return true;
}

bool CheckedByteCursor::ReadBE16(uint16_t& value) noexcept
{
    const uint8_t* bytes = nullptr;
    if (!Take(2, bytes) || !bytes)
    {
        return false;
    }
    value = serialized_codec::ReadBE16(bytes);
    return true;
}

bool CheckedByteCursor::ReadBE32(uint32_t& value) noexcept
{
    const uint8_t* bytes = nullptr;
    if (!Take(4, bytes) || !bytes)
    {
        return false;
    }
    value = serialized_codec::ReadBE32(bytes);
    return true;
}

bool CheckedByteCursor::ReadBE64(uint64_t& value) noexcept
{
    const uint8_t* bytes = nullptr;
    if (!Take(8, bytes) || !bytes)
    {
        return false;
    }
    value = serialized_codec::ReadBE64(bytes);
    return true;
}

uint16_t ReadBE16(const uint8_t* pointer)
{
    return ReadBigEndian<uint16_t>(pointer);
}

uint32_t ReadBE32(const uint8_t* pointer)
{
    return ReadBigEndian<uint32_t>(pointer);
}

uint64_t ReadBE64(const uint8_t* pointer)
{
    return ReadBigEndian<uint64_t>(pointer);
}

uint32_t PrimitiveWidth(SerializedPrimitiveKind kind)
{
    return PrimitiveDecoder::Width(kind);
}

bool DecodePrimitive(const uint8_t* pointer, SerializedPrimitiveKind kind, double& value)
{
    return PrimitiveDecoder::DecodeOne(pointer, kind, value);
}

bool DecodePrimitiveExact(const uint8_t* pointer, SerializedPrimitiveKind kind, RootPrimitiveValue& value)
{
    return PrimitiveDecoder::DecodeOne(pointer, kind, value);
}

bool DecodePrimitive(const uint8_t* pointer, SerializedPrimitiveKind kind, RootPrimitiveValue& value)
{
    return DecodePrimitiveExact(pointer, kind, value);
}

std::string NormalizePrimitiveType(std::string type)
{
    const auto first = type.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
    {
        return {};
    }
    const auto last = type.find_last_not_of(" \t\r\n");
    type = type.substr(first, last - first + 1);
    if (type.rfind("std::", 0) == 0)
    {
        type.erase(0, 5);
    }
    return type;
}

} // namespace duckdb::rootlake::serialized_codec
