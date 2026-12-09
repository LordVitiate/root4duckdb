#include "root4duckdb/direct/root_scan_scalar_actual.hpp"

namespace duckdb::rootlake::direct::execution
{

rootlake::RootScalarActual PrimitiveScalarActual(const LogicalType& logical_type,
                                                 const rootlake::RootPrimitiveValue& value)
{
    switch (value.kind)
    {
    case rootlake::RootPrimitiveKind::SIGNED:
        return rootlake::RootScalarActual::Signed(value.signed_value, logical_type);
    case rootlake::RootPrimitiveKind::UNSIGNED:
        return rootlake::RootScalarActual::Unsigned(value.unsigned_value, logical_type);
    case rootlake::RootPrimitiveKind::FLOATING:
        return rootlake::RootScalarActual::Numeric(logical_type, value.floating_value);
    }
    return rootlake::RootScalarActual::Null(logical_type);
}

} // namespace duckdb::rootlake::direct::execution
