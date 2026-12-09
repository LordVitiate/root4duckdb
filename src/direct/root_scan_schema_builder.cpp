#include "root4duckdb/direct/root_scan_schema_builder.hpp"
#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_offset_types.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include <algorithm>
#include <set>
#include <sstream>
#include <utility>

namespace duckdb::rootlake::direct
{
namespace
{

void LowerAscii(std::string& value)
{
    for (auto& character : value)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
}

} // namespace

void RootScanSchemaBuilder::AddEntryIdColumn(RootScanBindData& bind_data, std::vector<std::string>& return_names,
                                             std::vector<LogicalType>& return_types) const
{
    return_names.emplace_back("entry_id");
    return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
    RootScanColumn column;
    column.name = "entry_id";
    bind_data.columns.emplace_back(std::move(column));
}

void RootScanSchemaBuilder::BindDirectPrimitives(RootScanBindData& bind_data, TFile& file,
                                                 const std::string& path_prefix,
                                                 const std::vector<std::string>& matching_paths,
                                                 std::vector<std::string>& return_names,
                                                 std::vector<LogicalType>& return_types) const
{
    RootDebug("BIND.PRIMITIVES_BEGIN",
              "prefix=" + path_prefix + " matching_paths=" + std::to_string(matching_paths.size()));
    std::vector<RootScanColumn> resolved_columns;
    std::set<std::string> seen_value_names;
    std::vector<std::string> ordered_index_names;
    std::set<std::string> seen_index_names;
    for (const auto& full_path : matching_paths)
    {
        const std::string rest =
            full_path.size() < path_prefix.size() ? std::string() : full_path.substr(path_prefix.size());
        if (rest.find('/') != std::string::npos)
        {
            continue;
        }
        std::string flat_name = rest;
        if (flat_name.empty())
        {
            std::string clean_prefix = path_prefix;
            if (!clean_prefix.empty() && clean_prefix.back() == '/')
            {
                clean_prefix.pop_back();
            }
            if (clean_prefix.size() >= 6 && clean_prefix.substr(clean_prefix.size() - 6) == "/value")
            {
                clean_prefix.resize(clean_prefix.size() - 6);
            }
            const size_t last_slash = clean_prefix.find_last_of('/');
            flat_name = last_slash == std::string::npos ? clean_prefix : clean_prefix.substr(last_slash + 1);
        }
        std::string lower_name = flat_name;
        LowerAscii(lower_name);
        if (!seen_value_names.insert(lower_name).second)
        {
            continue;
        }
        const auto parsed = rootlake::ParsePathPrefix(full_path);
        if (parsed.fields.empty())
        {
            continue;
        }
        const auto resolved_path = rootlake::ResolveRootPath(file, full_path);
        if (resolved_path.levels.empty())
        {
            continue;
        }
        const auto& leaf = resolved_path.levels.back();
        if (!leaf.is_primitive && !leaf.is_string)
        {
            continue;
        }
        RootScanColumn column;
        column.name = flat_name;
        column.logical_path = full_path;
        column.root_class_name = resolved_path.path.root_class;
        column.root_type = leaf.type;
        column.is_string = leaf.is_string;
        column.levels = resolved_path.levels;
        column.index_signature = rootlake::IndexSignature(column.levels);
        if (!column.index_signature.empty())
        {
            std::stringstream signature(column.index_signature);
            std::string index_name;
            while (std::getline(signature, index_name, ','))
            {
                if (!index_name.empty())
                {
                    column.index_names.push_back(index_name);
                }
                std::string lower_index = index_name;
                LowerAscii(lower_index);
                if (seen_index_names.insert(lower_index).second)
                {
                    ordered_index_names.push_back(index_name);
                }
            }
        }
        column.logical_type = rootlake::RootTypeToScanLogicalType(leaf.type, leaf.is_string, true);
        resolved_columns.push_back(std::move(column));
    }
    AddEntryIdColumn(bind_data, return_names, return_types);
    const std::string root_class_name = rootlake::ParsePathPrefix(path_prefix).root_class;
    for (const auto& index_name : ordered_index_names)
    {
        RootScanColumn index_column;
        index_column.name = index_name;
        index_column.is_virtual_index = true;
        index_column.root_class_name = root_class_name;
        bind_data.columns.emplace_back(std::move(index_column));
        return_names.emplace_back(index_name);
        return_types.emplace_back(LogicalType(LogicalTypeId::INTEGER));
    }
    for (auto& column : resolved_columns)
    {
        return_names.emplace_back(column.name);
        return_types.emplace_back(column.logical_type);
        bind_data.columns.emplace_back(std::move(column));
    }
}

void RootScanSchemaBuilder::BindEmptyResult(RootScanBindData& bind_data, const std::string& path_prefix,
                                            std::vector<std::string>& return_names,
                                            std::vector<LogicalType>& return_types) const
{
    bind_data.SelectEmptyMode();
    bind_data.total_rows = 0;
    AddEntryIdColumn(bind_data, return_names, return_types);
    if (path_prefix.empty())
    {
        return;
    }
    std::string clean_prefix = path_prefix;
    if (clean_prefix.back() == '/')
    {
        clean_prefix.pop_back();
    }
    const size_t last_slash = clean_prefix.find_last_of('/');
    const std::string container_name =
        last_slash == std::string::npos ? clean_prefix : clean_prefix.substr(last_slash + 1);
    if (container_name.find("vec") != 0 && container_name.find("set") != 0)
    {
        return;
    }
    RootScanColumn index_column;
    index_column.name = container_name + "_idx";
    index_column.is_virtual_index = true;
    index_column.root_class_name = rootlake::ParsePathPrefix(path_prefix).root_class;
    return_names.emplace_back(index_column.name);
    return_types.emplace_back(LogicalType(LogicalTypeId::INTEGER));
    bind_data.columns.emplace_back(std::move(index_column));
}

void RootScanSchemaBuilder::AddMultiFileIdentityColumns(RootScanBindData& bind_data,
                                                        std::vector<std::string>& return_names,
                                                        std::vector<LogicalType>& return_types) const
{
    if (!bind_data.IsMultiFile() || bind_data.IsBrowseMode() || bind_data.source_id_column != DConstants::INVALID_INDEX)
    {
        return;
    }
    bind_data.source_id_column = bind_data.columns.size();
    RootScanColumn source_id;
    source_id.name = "source_id";
    source_id.root_type = "ULong64_t";
    bind_data.columns.push_back(std::move(source_id));
    return_names.emplace_back("source_id");
    return_types.emplace_back(LogicalTypeId::UBIGINT);
    bind_data.source_path_column = bind_data.columns.size();
    RootScanColumn source_path;
    source_path.name = "source_path";
    source_path.root_type = "string";
    source_path.is_string = true;
    bind_data.columns.push_back(std::move(source_path));
    return_names.emplace_back("source_path");
    return_types.emplace_back(LogicalTypeId::VARCHAR);
}

} // namespace duckdb::rootlake::direct
