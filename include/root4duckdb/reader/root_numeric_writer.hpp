#ifndef ROOT4DUCKDB_READER_ROOT_NUMERIC_WRITER_HPP
#define ROOT4DUCKDB_READER_ROOT_NUMERIC_WRITER_HPP

#include "root4duckdb/reader/root_primitive_value.hpp"
#include "duckdb/common/types/vector.hpp"

namespace duckdb::rootlake
{

bool WriteNumericValue(Vector& vector, idx_t row, const rootlake::RootPrimitiveValue& value);

} // namespace duckdb::rootlake

#endif
