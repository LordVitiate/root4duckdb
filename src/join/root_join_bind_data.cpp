#include "root4duckdb/join/root_join_bind_data.hpp"

namespace duckdb::rootlake
{

unique_ptr<FunctionData> RootJoinBindData::Copy() const
{
    auto result = make_uniq<RootJoinBindData>();
    result->left = left->Copy();
    result->right = right->Copy();
    result->columns = columns;
    result->key_depth = key_depth;
    return result;
}

bool RootJoinBindData::Equals(const FunctionData&) const
{
    return false;
}

bool RootJoinBindData::SupportStatementCache() const
{
    return false;
}

} // namespace duckdb::rootlake
