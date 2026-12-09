#include "root4duckdb/reader/root_primitive_memory.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include "duckdb/common/exception.hpp"

#include <cstdint>
#include <cstring>

namespace duckdb::rootlake
{

namespace
{

template <class T> T LoadRootPrimitive(const void* pointer) noexcept
{
    T value{};
    std::memcpy(&value, pointer, sizeof(value));
    return value;
}

template <class Consumer>
decltype(auto) VisitMemoryPrimitive(void* pointer, MemoryPrimitiveKind kind, Consumer&& consume)
{
    if (!pointer)
    {
        return consume(0.0);
    }
    switch (kind)
    {
    case MemoryPrimitiveKind::BOOLEAN:
        return consume(static_cast<uint8_t>(LoadRootPrimitive<uint8_t>(pointer) != 0));
    case MemoryPrimitiveKind::INT8:
        return consume(LoadRootPrimitive<int8_t>(pointer));
    case MemoryPrimitiveKind::UINT8:
        return consume(LoadRootPrimitive<uint8_t>(pointer));
    case MemoryPrimitiveKind::INT16:
        return consume(LoadRootPrimitive<int16_t>(pointer));
    case MemoryPrimitiveKind::UINT16:
        return consume(LoadRootPrimitive<uint16_t>(pointer));
    case MemoryPrimitiveKind::INT32:
        return consume(LoadRootPrimitive<int32_t>(pointer));
    case MemoryPrimitiveKind::UINT32:
        return consume(LoadRootPrimitive<uint32_t>(pointer));
    case MemoryPrimitiveKind::LONG:
        return consume(static_cast<int64_t>(LoadRootPrimitive<long>(pointer)));
    case MemoryPrimitiveKind::ULONG:
        return consume(static_cast<uint64_t>(LoadRootPrimitive<unsigned long>(pointer)));
    case MemoryPrimitiveKind::INT64:
        return consume(LoadRootPrimitive<int64_t>(pointer));
    case MemoryPrimitiveKind::UINT64:
        return consume(LoadRootPrimitive<uint64_t>(pointer));
    case MemoryPrimitiveKind::FLOAT32:
        return consume(LoadRootPrimitive<float>(pointer));
    case MemoryPrimitiveKind::FLOAT64:
        return consume(LoadRootPrimitive<double>(pointer));
    default:
        throw NotImplementedException("Unsupported primitive ROOT memory type");
    }
}

} // namespace

MemoryPrimitiveKind ResolveMemoryPrimitive(const std::string& raw_type)
{
    const auto type = PrimitiveBaseType(raw_type);
    if (type == "Bool_t" || type == "bool" || type == "O")
    {
        return MemoryPrimitiveKind::BOOLEAN;
    }
    if (type == "Char_t" || type == "char" || type == "b")
    {
        return MemoryPrimitiveKind::INT8;
    }
    if (type == "UChar_t" || type == "unsigned char" || type == "B")
    {
        return MemoryPrimitiveKind::UINT8;
    }
    if (type == "Short_t" || type == "short" || type == "S")
    {
        return MemoryPrimitiveKind::INT16;
    }
    if (type == "UShort_t" || type == "unsigned short" || type == "s")
    {
        return MemoryPrimitiveKind::UINT16;
    }
    if (type == "Int_t" || type == "int" || type == "I")
    {
        return MemoryPrimitiveKind::INT32;
    }
    if (type == "UInt_t" || type == "unsigned int" || type == "i")
    {
        return MemoryPrimitiveKind::UINT32;
    }
    if (type == "Long_t" || type == "long")
    {
        return MemoryPrimitiveKind::LONG;
    }
    if (type == "ULong_t" || type == "unsigned long")
    {
        return MemoryPrimitiveKind::ULONG;
    }
    if (type == "Long64_t" || type == "long long" || type == "L")
    {
        return MemoryPrimitiveKind::INT64;
    }
    if (type == "ULong64_t" || type == "unsigned long long" || type == "l")
    {
        return MemoryPrimitiveKind::UINT64;
    }
    if (type == "Float_t" || type == "float" || type == "F")
    {
        return MemoryPrimitiveKind::FLOAT32;
    }
    if (type == "Double_t" || type == "double" || type == "D")
    {
        return MemoryPrimitiveKind::FLOAT64;
    }
    return MemoryPrimitiveKind::UNKNOWN;
}

RootPrimitiveValue ReadPrimitiveValue(void* pointer, MemoryPrimitiveKind kind)
{
    return VisitMemoryPrimitive(pointer, kind, [](auto value) { return MakeRootPrimitive(value); });
}

void AppendPrimitiveValue(RootNumericBuffer& output, void* pointer, MemoryPrimitiveKind kind)
{
    VisitMemoryPrimitive(pointer, kind, [&](auto value) { output.AppendNative(value); });
}

double ReadPrimitiveAsDouble(void* pointer, MemoryPrimitiveKind kind)
{
    return VisitMemoryPrimitive(pointer, kind, [](auto value) { return static_cast<double>(value); });
}

} // namespace duckdb::rootlake
