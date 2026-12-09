#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_RECOVERY_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_RECOVERY_HPP

#include "root4duckdb/index/root_index_file_plan.hpp"
#include "root4duckdb/index/root_index_global_state.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace duckdb
{
class DatabaseInstance;

namespace rootlake
{

void RestoreCheckpoints(DatabaseInstance& database, const std::filesystem::path& staging,
                        const std::string& dataset_id, const std::string& snapshot_id,
                        const std::vector<RootIndexFilePlan>& plans, BuildIndexGlobalState& state);

} // namespace rootlake
} // namespace duckdb

#endif
