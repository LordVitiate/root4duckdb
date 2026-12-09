#include "root4duckdb/reader/root_numeric_writer.hpp"

namespace duckdb::rootlake
{

bool WriteNumericValue(Vector& vector, idx_t row, const rootlake::RootPrimitiveValue& value)
{
    switch (vector.GetType().id())
    {
    case LogicalTypeId::TINYINT:
        FlatVector::GetDataMutable<int8_t>(vector)[row] = value.AsInteger<int8_t>();
        break;
    case LogicalTypeId::UTINYINT:
        FlatVector::GetDataMutable<uint8_t>(vector)[row] = value.AsInteger<uint8_t>();
        break;
    case LogicalTypeId::SMALLINT:
        FlatVector::GetDataMutable<int16_t>(vector)[row] = value.AsInteger<int16_t>();
        break;
    case LogicalTypeId::USMALLINT:
        FlatVector::GetDataMutable<uint16_t>(vector)[row] = value.AsInteger<uint16_t>();
        break;
    case LogicalTypeId::INTEGER:
        FlatVector::GetDataMutable<int32_t>(vector)[row] = value.AsInteger<int32_t>();
        break;
    case LogicalTypeId::UINTEGER:
        FlatVector::GetDataMutable<uint32_t>(vector)[row] = value.AsInteger<uint32_t>();
        break;
    case LogicalTypeId::BIGINT:
        FlatVector::GetDataMutable<int64_t>(vector)[row] = value.AsSigned();
        break;
    case LogicalTypeId::UBIGINT:
        FlatVector::GetDataMutable<uint64_t>(vector)[row] = value.AsUnsigned();
        break;
    case LogicalTypeId::FLOAT:
        FlatVector::GetDataMutable<float>(vector)[row] = value.AsFloat();
        break;
    case LogicalTypeId::DOUBLE:
        FlatVector::GetDataMutable<double>(vector)[row] = value.AsDouble();
        break;
    case LogicalTypeId::BOOLEAN:
        FlatVector::GetDataMutable<bool>(vector)[row] = value.AsBool();
        break;
    default:
        FlatVector::ValidityMutable(vector).SetInvalid(row);
        return false;
    }
    FlatVector::ValidityMutable(vector).SetValid(row);
    return true;
}

} // namespace duckdb::rootlake
