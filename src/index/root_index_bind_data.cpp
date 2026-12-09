#include "root4duckdb/index/root_index_bind_data.hpp"

namespace duckdb::rootlake
{

unique_ptr<FunctionData> BuildIndexBindData::Copy() const
{
    auto result = make_uniq<BuildIndexBindData>(*this);
    return result;
}

bool BuildIndexBindData::Equals(const FunctionData&) const
{
    return false;
}

bool BuildIndexBindData::SupportStatementCache() const
{
    return false;
}

} // namespace duckdb::rootlake
