#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_SCALAR_ACTUAL_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_SCALAR_ACTUAL_HPP

#include "root4duckdb/reader/root_scalar_actual.hpp"
#include "root4duckdb/reader/root_primitive_value.hpp"

namespace duckdb::rootlake::direct::execution
{

rootlake::RootScalarActual PrimitiveScalarActual(const LogicalType& logical_type,
                                                 const rootlake::RootPrimitiveValue& value);

} // namespace duckdb::rootlake::direct::execution

#endif
