#include "root4duckdb/dataset/root_dataset_bind_data.hpp"

namespace duckdb::rootlake
{

unique_ptr<FunctionData> DatasetBindData::Copy() const
{
    auto result = make_uniq<DatasetBindData>(*this);
    return result;
}

bool DatasetBindData::Equals(const FunctionData&) const
{
    return false;
}

bool DatasetBindData::SupportStatementCache() const
{
    return false;
}

} // namespace duckdb::rootlake
