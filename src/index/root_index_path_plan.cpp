#include "root4duckdb/index/root_index_path_plan.hpp"

#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_offset_types.hpp"

#include <algorithm>
#include <utility>

namespace duckdb::rootlake
{

void WriteRootIndexSchemaRows(RootFileIndexMetadata& metadata, const std::string& schema_id,
                              const std::string& column_id, const std::string& logical_path,
                              const ParsedPath& path, const std::vector<PathLevel>& levels)
{
    const std::string access_plan_id = Hex64(FNV1a64(logical_path, FNV1a64(schema_id)) ^ 0x9F6ABC31ULL);
    const auto leaf_type = PrimitiveBaseType(levels.back().type);
    RootSchemaMetadataRow schema;
    schema.index_version = ROOT_LAKE_INDEX_VERSION;
    schema.schema_id = schema_id;
    schema.column_id = column_id;
    schema.logical_path = logical_path;
    schema.root_class = path.root_class;
    schema.root_type = leaf_type;
    schema.duckdb_type = RootTypeToLogicalType(leaf_type).ToString();
    schema.access_plan_id = access_plan_id;
    schema.index_signature = IndexSignature(levels);
    schema.container_depth = static_cast<uint32_t>(IndexDepth(levels));
    metadata.schemas.push_back(std::move(schema));
    for (idx_t i = 0; i < levels.size(); ++i)
    {
        const auto& level = levels[i];
        RootAccessMetadataRow access;
        access.index_version = ROOT_LAKE_INDEX_VERSION;
        access.access_plan_id = access_plan_id;
        access.level_no = static_cast<uint32_t>(i);
        access.field_name = level.name;
        access.root_type = level.type;
        access.offset_in_parent = level.offset_in_parent;
        access.cumulative_offset = level.cumulative_offset;
        access.is_pointer = level.is_pointer;
        access.is_container = level.is_container;
        access.is_primitive = level.is_primitive;
        access.is_string = level.is_string;
        access.is_fixed_array = level.is_fixed_array;
        access.array_rank = static_cast<uint32_t>(level.array_dimensions.size());
        access.array_length = level.fixed_array_length;
        access.array_dimensions = ArrayDimensionsText(level.array_dimensions);
        access.element_size = level.element_size;
        metadata.access.push_back(std::move(access));
    }
}

void ApplyRootIndexRootBasketMetadata(RootIndexBasketAccumulator& basket, TBasket* root_basket)
{
    if (!root_basket)
    {
        return;
    }
    const auto root_compressed_size = static_cast<uint32_t>(std::max(0, root_basket->GetNbytes()));
    const auto root_physical_offset = static_cast<uint64_t>(std::max<Long64_t>(0, root_basket->GetSeekKey()));
    if (!basket.compressed_size)
    {
        basket.compressed_size = root_compressed_size;
    }
    if (!basket.physical_offset)
    {
        basket.physical_offset = root_physical_offset;
    }
    basket.key_length = static_cast<uint32_t>(std::max(0, root_basket->GetKeylen()));
    basket.uncompressed_size = static_cast<uint32_t>(std::max(0, root_basket->GetObjlen()));
}

void ApplyRootIndexSerializedBasketMetadata(RootIndexBasketAccumulator& basket, const SerializedBasketInfo& info)
{
    if (info.basket_number != static_cast<int32_t>(basket.basket_id))
    {
        return;
    }
    basket.key_length = info.key_length;
    basket.uncompressed_size = info.uncompressed_size;
    if (!basket.compressed_size)
    {
        basket.compressed_size = info.compressed_size;
    }
    if (!basket.physical_offset)
    {
        basket.physical_offset = info.physical_offset;
    }
    if (basket.section_map.empty() && !info.section_map.empty())
    {
        basket.section_map = info.section_map;
    }
}

RootIndexPathPlan PrepareRootIndexPath(const RootIndexBuildOptions& options, TFile& file, uint64_t total_entries,
                            const std::string& logical_path)
{
    RootIndexPathPlan plan;
    plan.logical_path = logical_path;
    const auto resolved = ResolveRootPath(file, logical_path, options.tree_name);
    const auto& parsed = resolved.path;
    const auto& levels = resolved.levels;
    if (!levels.back().is_primitive)
    {
        throw NotImplementedException("Indexed ROOT paths require a primitive numeric leaf; "
                                      "unsupported leaf type for " +
                                      logical_path + ": " + levels.back().type);
    }
    plan.statistics_double_safe = IsLosslessDoubleBackedType(levels.back().type);
    plan.schema_id = SchemaFingerprint(parsed.root_class, levels);
    plan.column_id = ColumnId(plan.schema_id, logical_path);
    plan.reader.Resolve(resolved);
    auto* physical_branch = plan.reader.PhysicalBranch();
    if (!physical_branch)
    {
        throw InvalidInputException("No persistent branch can provide entry ranges for " + logical_path);
    }
    const int basket_count = physical_branch->GetWriteBasket() + 1;
    auto* basket_entries = physical_branch->GetBasketEntry();
    auto* basket_bytes = physical_branch->GetBasketBytes();
    if (basket_count <= 0 || !basket_entries)
    {
        throw InvalidInputException("Physical branch has no persistent baskets: " +
                                    std::string(physical_branch->GetName()));
    }
    plan.baskets.reserve(static_cast<idx_t>(basket_count));
    for (int basket_id = 0; basket_id < basket_count; ++basket_id)
    {
        const uint64_t entry_begin = static_cast<uint64_t>(basket_entries[basket_id]);
        uint64_t entry_end =
            basket_id + 1 < basket_count ? static_cast<uint64_t>(basket_entries[basket_id + 1]) : total_entries;
        entry_end = std::min(entry_end, total_entries);
        if (entry_begin >= entry_end)
        {
            continue;
        }
        plan.baskets.emplace_back(options.bloom_bytes, options.bloom_false_positive_rate,
                                  static_cast<uint32_t>(basket_id));
        auto& basket = plan.baskets.back();
        basket.entry_begin = entry_begin;
        basket.entry_end = entry_end;
        const auto basket_seek = physical_branch->GetBasketSeek(basket_id);
        basket.physical_offset = basket_seek > 0 ? static_cast<uint64_t>(basket_seek) : 0;
        basket.compressed_size = basket_bytes ? static_cast<uint32_t>(std::max(0, basket_bytes[basket_id])) : 0;
        const bool serialized_metadata =
            options.root_access.reader_mode != RootReaderMode::OBJECT && plan.reader.SerializedPlan().Supported();
        if (!serialized_metadata)
        {
            ApplyRootIndexRootBasketMetadata(basket, physical_branch->GetBasket(basket_id));
            physical_branch->DropBaskets();
        }
    }
    return plan;
}

} // namespace duckdb::rootlake
