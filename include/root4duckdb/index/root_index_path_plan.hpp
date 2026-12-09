#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_PATH_PLAN_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_PATH_PLAN_HPP

#include "root4duckdb/index/root_index_basket_accumulator.hpp"
#include "root4duckdb/index/root_index_build_options.hpp"
#include "root4duckdb/index/root_index_metadata.hpp"
#include "root4duckdb/reader/root_path_reader.hpp"
#include "root4duckdb/serialized/root_serialized_basket_cache.hpp"

#include <string>
#include <vector>

class TBasket;
class TFile;

namespace duckdb::rootlake
{

struct RootIndexPathPlan
{
    std::string logical_path;
    RootPathReader reader;
    std::string schema_id;
    std::string column_id;
    std::vector<RootIndexBasketAccumulator> baskets;
    idx_t active_basket = 0;
    bool statistics_double_safe = true;
};

void WriteRootIndexSchemaRows(RootFileIndexMetadata& metadata, const std::string& schema_id,
                              const std::string& column_id, const std::string& logical_path,
                              const ParsedPath& path, const std::vector<PathLevel>& levels);
void ApplyRootIndexRootBasketMetadata(RootIndexBasketAccumulator& basket, TBasket* root_basket);
void ApplyRootIndexSerializedBasketMetadata(RootIndexBasketAccumulator& basket, const SerializedBasketInfo& info);
RootIndexPathPlan PrepareRootIndexPath(const RootIndexBuildOptions& options, TFile& file, uint64_t total_entries,
                                      const std::string& logical_path);

} // namespace duckdb::rootlake

#endif
