#include "root4duckdb/dataset/root_dataset_scan_binder.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_catalog.hpp"
#include "root4duckdb/dataset/root_dataset_predicates.hpp"
#include "root4duckdb/core/root_entry_intervals.hpp"
#include "root4duckdb/dataset/root_path_predicates.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/core/root_dictionary.hpp"
#include "duckdb/main/connection.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <memory>
#include <system_error>
#include <utility>

namespace duckdb::rootlake
{

unique_ptr<FunctionData> DatasetScanBinder::Bind(ClientContext& context, TableFunctionBindInput& input,
                                                 vector<LogicalType>& return_types, vector<string>& return_names) const
{
    auto bind = make_uniq<DatasetBindData>();
    bind->catalog_path = input.inputs[0].ToString();
    bind->logical_path = NormalizePath(input.inputs[1].ToString());
    RootDatasetCatalog catalog(context, bind->catalog_path, input.named_parameters);
    bind->sources = catalog.Sources();
    auto it = input.named_parameters.find("dictionary");
    if (it != input.named_parameters.end())
    {
        bind->dictionary = it->second.ToString();
    }
    std::string dictionary_cleanup;
    it = input.named_parameters.find("dictionary_cleanup");
    if (it != input.named_parameters.end())
    {
        dictionary_cleanup = it->second.ToString();
    }
    bind->root_access.dictionary_cleanup_mode = ParseDictionaryCleanupMode(dictionary_cleanup);
    it = input.named_parameters.find("tree_cache_bytes");
    if (it != input.named_parameters.end())
    {
        bind->root_access.tree_cache_bytes = it->second.GetValue<uint64_t>();
        bind->tree_cache_explicit = true;
    }
    it = input.named_parameters.find("reader_mode");
    if (it != input.named_parameters.end())
    {
        bind->root_access.reader_mode = ParseRootReaderMode(it->second.ToString());
    }
    it = input.named_parameters.find("raw_validation_entries");
    if (it != input.named_parameters.end())
    {
        bind->root_access.validation_entries = it->second.GetValue<uint32_t>();
    }
    it = input.named_parameters.find("raw_max_entry_bytes");
    if (it != input.named_parameters.end())
    {
        bind->root_access.max_entry_bytes = it->second.GetValue<uint64_t>();
    }
    it = input.named_parameters.find("raw_max_values_per_entry");
    if (it != input.named_parameters.end())
    {
        bind->root_access.max_values_per_entry = it->second.GetValue<uint64_t>();
    }
    bind->root_access.Validate();
    it = input.named_parameters.find("coalesce_gap_bytes");
    if (it != input.named_parameters.end())
    {
        bind->coalesce_gap_bytes = it->second.GetValue<uint64_t>();
    }
    it = input.named_parameters.find("require_fresh_index");
    if (it != input.named_parameters.end())
    {
        bind->require_fresh_index = it->second.GetValue<bool>();
    }
    it = input.named_parameters.find("max_open_files");
    if (it != input.named_parameters.end())
    {
        bind->max_open_files = it->second.GetValue<uint32_t>();
    }
    it = input.named_parameters.find("memory_budget_bytes");
    if (it != input.named_parameters.end())
    {
        bind->memory_budget_bytes = it->second.GetValue<uint64_t>();
    }
    it = input.named_parameters.find("estimated_reader_bytes");
    if (it != input.named_parameters.end())
    {
        bind->estimated_reader_bytes = it->second.GetValue<uint64_t>();
    }
    it = input.named_parameters.find("row_limit");
    if (it != input.named_parameters.end())
    {
        bind->row_limit = it->second.GetValue<uint64_t>();
    }
    if (bind->estimated_reader_bytes == 0)
    {
        throw InvalidInputException("estimated_reader_bytes must be positive");
    }
    LoadRootDictionary(bind->dictionary);
    auto schema_set = catalog.LoadSchemas(bind->logical_path);
    bind->schemas = std::move(schema_set.schemas);
    bind->schema_lookup = std::move(schema_set.lookup);
    bind->index_names = std::move(schema_set.index_names);
    bind->value_type = schema_set.value_type;
    bind->value_column = 1 + bind->index_names.size();
    bind->sources.snapshot_id = catalog.PathSnapshot(bind->logical_path);
    it = input.named_parameters.find("path_predicates");
    if (it != input.named_parameters.end())
    {
        ParsePathPredicates(catalog, *bind, it->second.ToString());
    }
    ParseEntrySelectionOptions(input, bind->entry_selection, bind->entry_selection_active);
    {
        const auto files_relation = CatalogIndexRelationSQL(bind->sources, "files",
                                                            bind->schemas, bind->sources.snapshot_id);
        std::string sql = "WITH source_files AS (SELECT file_id, value_count, total_entries, event_base, "
                          "max(event_base::HUGEINT + total_entries::HUGEINT) OVER (ORDER BY event_base, file_id "
                          "ROWS BETWEEN UNBOUNDED PRECEDING AND 1 PRECEDING) AS previous_end FROM " + files_relation +
                          " WHERE column_id IN " + IdListSQL(bind->schemas, true) +
                          " AND schema_id IN " + IdListSQL(bind->schemas, false);
        if (!bind->sources.snapshot_id.empty())
        {
            sql += " AND snapshot_id = " + SqlLiteral(bind->sources.snapshot_id);
        }
        sql += ") SELECT COALESCE(sum(value_count),0)::UBIGINT, "
               "LEAST(COALESCE(sum(total_entries::HUGEINT),0),18446744073709551615::HUGEINT)::UBIGINT, "
               "count(*)=count(DISTINCT file_id) AND COALESCE(bool_and("
               "event_base IS NOT NULL AND total_entries IS NOT NULL AND event_base>=0 AND total_entries>=0 "
               "AND (total_entries>0 OR value_count=0) "
               "AND event_base::HUGEINT+total_entries::HUGEINT<=18446744073709551615::HUGEINT "
               "AND (previous_end IS NULL OR event_base::HUGEINT>=previous_end)),true) FROM source_files";
        Connection connection(*context.db);
        auto result = connection.Query(sql);
        EnsureQueryOK(*result, "estimate ROOT dataset cardinality");
        auto chunk = result->Fetch();
        if (!chunk || chunk->size() != 1)
        {
            throw IOException("ROOT dataset cardinality query returned no row");
        }
        const auto total = chunk->GetValue(0, 0).GetValue<uint64_t>();
        bind->estimated_cardinality =
            static_cast<idx_t>(std::min<uint64_t>(total, static_cast<uint64_t>(std::numeric_limits<idx_t>::max())));
        const auto entries = chunk->GetValue(1, 0).GetValue<uint64_t>();
        bind->event_group_upper_bound = static_cast<idx_t>(std::min<uint64_t>(entries, bind->estimated_cardinality));
        bind->event_group_ownership = (!bind->sources.sql_tables || bind->sources.pinned_iceberg) &&
                                      !bind->sources.snapshot_id.empty() && chunk->GetValue(2, 0).GetValue<bool>();
    }
    return_names.push_back("event_fk");
    return_types.push_back(LogicalType::UBIGINT);
    for (const auto& index_name : bind->index_names)
    {
        return_names.push_back(index_name);
        return_types.push_back(LogicalType::INTEGER);
    }
    return_names.push_back("value");
    return_types.push_back(bind->value_type);
    bind->source_id_column = return_names.size();
    return_names.push_back("source_id");
    return_types.push_back(LogicalType::VARCHAR);
    bind->entry_id_column = return_names.size();
    return_names.push_back("entry_id");
    return_types.push_back(LogicalType::UBIGINT);
    return bind;
}

} // namespace duckdb::rootlake
