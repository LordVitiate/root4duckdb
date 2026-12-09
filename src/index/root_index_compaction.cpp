#include "root4duckdb/index/root_index_compaction.hpp"
#include "root4duckdb/index/root_index_schema.hpp"

#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/core/root_text.hpp"
#include "duckdb/main/connection.hpp"

#include <algorithm>
#include <filesystem>
#include <tuple>
#include <vector>

namespace duckdb::rootlake
{

namespace fs = std::filesystem;

void CompactRootIndexParquet(DatabaseInstance& database, const std::string& staging_root, bool compact_passthrough,
                             const std::function<void(idx_t, idx_t)>& progress)
{
    Connection connection(database);
    const auto staging = fs::path(staging_root);
    const auto parts = staging / "parts";
    const std::vector<std::tuple<std::string, std::string, bool, bool, std::string>> tables = {
        {"root_files.parquet", "root_files.parquet", false, true, "files"},
        {"root_schemas.parquet", "root_schemas.parquet", true, false, "schemas"},
        {"root_access_levels.parquet", "root_access_levels.parquet", true, false, "access"},
        {"root_baskets.parquet", "root_baskets.parquet", false, true, "baskets"},
    };
    const auto total = static_cast<idx_t>(std::count_if(
        tables.begin(), tables.end(), [compact_passthrough](const auto& entry)
        { return compact_passthrough || !std::get<3>(entry); }));
    idx_t completed = 0;
    for (const auto& entry : tables)
    {
        if (std::get<3>(entry) && !compact_passthrough)
        {
            continue;
        }
        const auto final = staging / std::get<1>(entry);
        if (fs::exists(final))
        {
            auto verify = connection.Query("SELECT count(*) FROM read_parquet(" + SqlLiteral(final.string()) + ")");
            EnsureQueryOK(*verify, "validate completed ROOT metadata compaction");
            if (progress)
            {
                progress(++completed, total);
            }
            continue;
        }
        const auto pending = fs::path(final.string() + ".pending");
        std::error_code error;
        fs::remove(pending, error);
        if (error)
        {
            throw IOException("Cannot clear abandoned ROOT compaction: " + error.message());
        }
        const auto glob = SqlLiteral((parts / "*" / "segment-*" / std::get<0>(entry)).string());
        auto result = connection.Query("COPY (SELECT " + std::string(std::get<2>(entry) ? "DISTINCT " : "") +
                                       RootIndexParquetProjection(std::get<4>(entry)) +
                                       " FROM read_parquet(" + glob + ", union_by_name=true)) TO " +
                                       SqlLiteral(pending.string()) +
                                       " (FORMAT PARQUET, COMPRESSION ZSTD, ROW_GROUP_SIZE 262144, " +
                                       RootIndexFieldIdsSQL(std::get<4>(entry)) + ")");
        EnsureQueryOK(*result, "compact " + std::get<1>(entry));
        fs::rename(pending, final);
        if (progress)
        {
            progress(++completed, total);
        }
    }
}

} // namespace duckdb::rootlake
