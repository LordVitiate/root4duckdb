#ifndef ROOT4DUCKDB_READER_ROOT_PRIMITIVE_VALUE_HPP
#define ROOT4DUCKDB_READER_ROOT_PRIMITIVE_VALUE_HPP

#include <cstdint>
#include <string>
#include <type_traits>

namespace duckdb::rootlake
{

enum class RootPrimitiveKind : uint8_t
{
    SIGNED,
    UNSIGNED,
    FLOATING
};

/// Exact scalar numeric value used by comparisons, statistics and SQL conversion.
struct RootPrimitiveValue
{
    RootPrimitiveKind kind = RootPrimitiveKind::FLOATING;
    int64_t signed_value = 0;
    uint64_t unsigned_value = 0;
    double floating_value = 0.0;

    void AssignSigned(int64_t value) noexcept;
    void AssignUnsigned(uint64_t value) noexcept;
    void AssignFloating(double value) noexcept;

    static RootPrimitiveValue Signed(int64_t value);
    static RootPrimitiveValue Unsigned(uint64_t value);
    static RootPrimitiveValue Floating(double value);

    int64_t AsSigned() const;
    uint64_t AsUnsigned() const;
    double AsDouble() const;
    float AsFloat() const;
    bool AsBool() const;

    // Defined in the .cpp file for the eight supported SQL integer types.
    template <class T> T AsInteger() const;
};

template <class T> RootPrimitiveValue MakeRootPrimitive(T value) noexcept;

} // namespace duckdb::rootlake

#include "root4duckdb/reader/root_primitive_value.tpp"

#endif
