#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/core/root_missing_dictionary_scope.hpp"
#include "root4duckdb/direct/root_describe.hpp"
#include "root4duckdb/core/root_text.hpp"

#include "root4duckdb/core/root_dictionary.hpp"
#include "root4duckdb/core/root_file_opener.hpp"
#include "root4duckdb/core/root_input_resolver.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/reader/root_object_reader.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_offset_reader.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/common/types/vector.hpp"

#include <algorithm>
#include <memory>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

namespace duckdb
{
namespace
{
unique_ptr<FunctionData> RootDescribeBind(
    ClientContext& context,
    TableFunctionBindInput& input,
    vector<LogicalType>& return_types,
    vector<Identifier>& return_names);
unique_ptr<GlobalTableFunctionState> RootDescribeInit(ClientContext&, TableFunctionInitInput&);
void RootDescribeFunction(ClientContext&, TableFunctionInput& input, DataChunk& output);

} // namespace

void RegisterRootDescribe(ExtensionLoader& loader)
{
    TableFunction root_describe(
        "root_describe",
        {LogicalType::VARCHAR, LogicalType::VARCHAR},
        RootDescribeFunction,
        RootDescribeBind,
        RootDescribeInit);
    root_describe.GetSignature().WithTypedKwargs("options",
                                            [](TypedKwargs& options)
                                            {
                                                options.Add("dictionary", LogicalType::VARCHAR);
                                                options.Add("physical_metadata", LogicalType::BOOLEAN);
                                            });
    loader.RegisterFunction(root_describe);
}

namespace
{


using RootDescribeRow = rootlake::RootPathChild;

struct RootDescribeBindData final : public TableFunctionData
{
    std::vector<RootDescribeRow> rows;
    bool physical_metadata = false;
};

struct RootDescribeGlobalState final : public GlobalTableFunctionState
{
    idx_t offset = 0;
    idx_t MaxThreads() const override
    {
        return 1;
    }
};


std::unique_ptr<TFile> OpenDescribeRepresentative(ClientContext& context, const std::string& input)
{
    const auto sources = rootlake::RootInputResolver(context).Resolve(input);
    std::vector<std::string> failures;
    for (const auto& source : sources)
    {
        auto opened = rootlake::OpenRootFile(source);
        if (opened)
        {
            return std::move(opened.file);
        }
        failures.push_back(source + ": " + opened.error);
    }
    throw IOException(
        rootlake::RootOpenFailureMessage("root_describe could not open a representative ROOT input", failures));
}

unique_ptr<FunctionData> RootDescribeBind(ClientContext& context, TableFunctionBindInput& input,
                                          vector<LogicalType>& return_types, vector<Identifier>& return_names)
{
    rootlake::RootMissingDictionaryScope dictionary_diagnostics;
    if (input.inputs.size() != 2)
    {
        throw InvalidInputException("root_describe requires (input, path)");
    }
    const auto input_spec = input.inputs[0].ToString();
    const auto raw_path = input.inputs[1].ToString();
    if (raw_path.empty())
    {
        throw InvalidInputException("root_describe path must not be empty");
    }
    auto dictionary = input.named_parameters.find("dictionary");
    if (dictionary != input.named_parameters.end() && !dictionary->second.ToString().empty())
    {
        rootlake::LoadRootDictionary(context, dictionary->second.ToString());
    }
    auto file = OpenDescribeRepresentative(context, input_spec);
    auto result = make_uniq<RootDescribeBindData>();
    const auto requested = rootlake::NormalizePath(raw_path);
    const auto parsed = rootlake::ParsePathPrefix(raw_path);
    const auto metadata = input.named_parameters.find("physical_metadata");
    result->physical_metadata = metadata != input.named_parameters.end() &&
                                !metadata->second.IsNull() && metadata->second.GetValue<bool>();
    if (result->physical_metadata)
    {
        if (!rootlake::DescribePhysicalPath(*file, requested, result->rows, true))
        {
            throw InvalidInputException("ROOT physical path not found: " + requested);
        }
    }
    else if ((!parsed.root_class.empty() && rootlake::HasSemanticObjectTreePath(*file, parsed.root_class)) ||
        !rootlake::DescribePhysicalPath(*file, requested, result->rows))
    {
        if (parsed.root_class.empty())
        {
            throw InvalidInputException("root_describe path must select a ROOT class/object");
        }
        auto* root_class = TClass::GetClass(parsed.root_class.c_str());
        if (!root_class || !root_class->HasDictionary())
        {
            throw InvalidInputException("root_describe semantic path '" + requested +
                                        "' requires a compatible ROOT dictionary");
        }
        auto* tree = rootlake::FindTree(*file, "", parsed.root_class);
        if (!tree || !rootlake::FindObjectBranch(*tree, parsed.root_class))
        {
            throw IOException("root_describe cannot find ROOT object branch for " + parsed.root_class);
        }
        std::vector<rootlake::RootPathChild> children;
        if (!rootlake::DescribeSemanticPath(root_class, parsed, raw_path, children))
        {
            throw InvalidInputException("root_describe cannot resolve semantic path: " + requested);
        }
        result->rows.reserve(children.size());
        for (auto& child : children)
        {
            RootDescribeRow row;
            row.path = std::move(child.path);
            row.name = std::move(child.name);
            row.kind = std::move(child.kind);
            row.root_type = std::move(child.root_type);
            row.is_primitive = child.is_primitive;
            row.is_string = child.is_string;
            row.is_container = child.is_container;
            row.is_fixed_array = child.is_fixed_array;
            row.is_pointer = child.is_pointer;
            result->rows.push_back(std::move(row));
        }
    }
    std::sort(result->rows.begin(), result->rows.end(),
              [](const RootDescribeRow& left, const RootDescribeRow& right)
              {
                  return left.path < right.path;
              });
    return_names = {"path",      "name",         "kind",           "root_type", "is_primitive",
                    "is_string", "is_container", "is_fixed_array", "is_pointer"};
    return_types = {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR,
                    LogicalType::VARCHAR, LogicalType::BOOLEAN, LogicalType::BOOLEAN,
                    LogicalType::BOOLEAN, LogicalType::BOOLEAN, LogicalType::BOOLEAN};
    if (result->physical_metadata)
    {
        const std::vector<Identifier> names = {"tree_name", "key_cycle", "tree_entries", "top_level_branch_count",
            "max_branch_depth", "branch_name", "parent_branch", "branch_class", "clones_element_type", "branch_depth",
            "branch_entries", "compressed_bytes", "leaf_count", "has_subbranches"};
        const std::vector<LogicalType> types = {LogicalType::VARCHAR, LogicalType::BIGINT, LogicalType::BIGINT,
            LogicalType::BIGINT, LogicalType::BIGINT, LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR,
            LogicalType::VARCHAR, LogicalType::BIGINT, LogicalType::BIGINT, LogicalType::BIGINT, LogicalType::BIGINT,
            LogicalType::BOOLEAN};
        return_names.insert(return_names.end(), names.begin(), names.end());
        return_types.insert(return_types.end(), types.begin(), types.end());
    }
    return result;
}

unique_ptr<GlobalTableFunctionState> RootDescribeInit(ClientContext&, TableFunctionInitInput&)
{
    return make_uniq<RootDescribeGlobalState>();
}

void WritePhysicalMetadata(DataChunk& output, idx_t row, const std::optional<rootlake::RootPhysicalMetadata>& metadata)
{
    auto string_value = [&](idx_t column, const std::string& value)
    {
        auto& vector = output.data[column];
        FlatVector::GetDataMutable<string_t>(vector)[row] = StringVector::AddString(vector, value);
        FlatVector::ValidityMutable(vector).SetValid(row);
    };
    auto number_value = [&](idx_t column, int64_t value)
    {
        auto& vector = output.data[column];
        FlatVector::GetDataMutable<int64_t>(vector)[row] = value;
        FlatVector::ValidityMutable(vector).SetValid(row);
    };
    for (idx_t column = 9; column < 23; ++column)
    {
        FlatVector::ValidityMutable(output.data[column]).SetInvalid(row);
    }
    if (!metadata)
    {
        return;
    }
    const auto& m = *metadata;
    string_value(9, m.tree_name);
    number_value(10, m.key_cycle);
    number_value(11, m.tree_entries);
    number_value(12, m.top_level_branch_count);
    number_value(13, m.max_branch_depth);
    number_value(20, m.compressed_bytes);
    if (!m.branch_name.empty())
    {
        string_value(14, m.branch_name);
        string_value(15, m.parent_branch);
        string_value(16, m.branch_class);
        string_value(17, m.clones_element_type);
        number_value(18, m.branch_depth);
        number_value(19, m.branch_entries);
        number_value(21, m.leaf_count);
        FlatVector::GetDataMutable<bool>(output.data[22])[row] = m.has_subbranches;
        FlatVector::ValidityMutable(output.data[22]).SetValid(row);
    }
}

void RootDescribeFunction(ClientContext&, TableFunctionInput& input, DataChunk& output)
{
    auto& bind = input.bind_data->Cast<RootDescribeBindData>();
    auto& global = input.global_state->Cast<RootDescribeGlobalState>();
    idx_t count = 0;
    while (global.offset < bind.rows.size() && count < STANDARD_VECTOR_SIZE)
    {
        const auto& row = bind.rows[global.offset++];
        FlatVector::GetDataMutable<string_t>(output.data[0])[count] = StringVector::AddString(output.data[0], row.path);
        FlatVector::GetDataMutable<string_t>(output.data[1])[count] = StringVector::AddString(output.data[1], row.name);
        FlatVector::GetDataMutable<string_t>(output.data[2])[count] = StringVector::AddString(output.data[2], row.kind);
        FlatVector::GetDataMutable<string_t>(output.data[3])[count] =
            StringVector::AddString(output.data[3], row.root_type);
        FlatVector::GetDataMutable<bool>(output.data[4])[count] = row.is_primitive;
        FlatVector::GetDataMutable<bool>(output.data[5])[count] = row.is_string;
        FlatVector::GetDataMutable<bool>(output.data[6])[count] = row.is_container;
        FlatVector::GetDataMutable<bool>(output.data[7])[count] = row.is_fixed_array;
        FlatVector::GetDataMutable<bool>(output.data[8])[count] = row.is_pointer;
        if (bind.physical_metadata)
        {
            WritePhysicalMetadata(output, count, row.physical);
        }
        ++count;
    }
    output.SetCardinalityUnsafe(count);
}

} // namespace

} // namespace duckdb
