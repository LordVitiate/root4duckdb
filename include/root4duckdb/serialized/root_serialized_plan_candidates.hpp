#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_PLAN_CANDIDATES_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_PLAN_CANDIDATES_HPP

#include "root4duckdb/serialized/root_serialized_plan.hpp"

namespace duckdb::rootlake::serialized_plan
{

bool IsTopObjectBranch(TBranch* branch, TClass* root_class);
bool ConfigureLeafProjection(const ParsedPath& path, const std::vector<PathLevel>& levels, TBranch* branch,
                             SerializedReadPlan& plan);
bool ConfigureCollectionBranchProjection(TClass* root_class, const ParsedPath& path,
                                         const std::vector<PathLevel>& levels, TBranch* branch,
                                         SerializedReadPlan& plan);
bool ConfigureInlineObjectBranchProjection(TClass* root_class, const ParsedPath& path,
                                           const std::vector<PathLevel>& levels, TBranch* branch,
                                           SerializedReadPlan& plan);
bool ConfigureRootProjection(TClass* root_class, const ParsedPath& path, const std::vector<PathLevel>& levels,
                             SerializedReadPlan& plan, std::string& reason);
bool ConfigureNestedFixedProjection(const ParsedPath& path, const std::vector<PathLevel>& levels,
                                    TClass* outer_element_class, SerializedReadPlan& plan);

} // namespace duckdb::rootlake::serialized_plan

#endif
