#include "root4duckdb/iceberg/root_iceberg_partition.hpp"
#include "root4duckdb/iceberg/root_iceberg_internal.hpp"
#include "root4duckdb/index/root_index_pipeline_utils.hpp"
#include "root4duckdb/index/root_index_schema.hpp"

#include "duckdb/main/connection.hpp"
#include "iceberg/partition_field.h"
#include "iceberg/partition_spec.h"
#include "iceberg/table.h"
#include "iceberg/transform.h"
#include "iceberg/type.h"
#include "iceberg/update/update_partition_spec.h"

#include <filesystem>
#include <fstream>
#include <optional>
#include <utility>

#include <nlohmann/json.hpp>

namespace duckdb::rootlake
{
namespace fs = std::filesystem;
using iceberg_internal::Ensure;
using iceberg_internal::SqlLiteral;
using iceberg_internal::Take;

std::shared_ptr<iceberg::PartitionSpec> MakeRootIndexPartitionSpec(const std::string& table,
                                                                 const iceberg::Schema& schema)
{
    const auto* field = RootIndexPartitionField(table);
    if (!field)
    {
        return iceberg::PartitionSpec::Unpartitioned();
    }
    std::vector<iceberg::PartitionField> fields;
    fields.emplace_back(field->id, iceberg::PartitionSpec::kLegacyPartitionDataIdStart, field->name,
                        iceberg::Transform::Identity());
    return std::shared_ptr<iceberg::PartitionSpec>(
        Take(iceberg::PartitionSpec::Make(schema, iceberg::PartitionSpec::kInitialSpecId, std::move(fields), false),
             "create ROOT index partition specification"));
}

std::shared_ptr<iceberg::PartitionSpec> EnsureRootIndexPartitionSpec(const std::string& name, iceberg::Table& table)
{
    auto actual = Take(table.spec(), "load ROOT index partition specification");
    const auto desired = MakeRootIndexPartitionSpec(name, *Take(table.schema(), "load ROOT index schema"));
    if (actual->fields().empty() && !desired->fields().empty())
    {
        auto update = Take(table.NewUpdatePartitionSpec(), "evolve ROOT index partition specification");
        update->AddField(RootIndexPartitionField(name)->name);
        Ensure(update->CheckErrors(), "validate ROOT index partition evolution");
        Ensure(update->Commit(), "commit ROOT index partition evolution");
        Ensure(table.Refresh(), "refresh ROOT index partition specification");
        actual = Take(table.spec(), "load evolved ROOT index partition specification");
    }
    if (!actual->CompatibleWith(*desired))
    {
        throw IOException("Unsupported ROOT index partition specification: " + name);
    }
    return actual;
}

namespace
{

struct PartitionGroup
{
    std::string value;
    uint64_t rows;
};

std::vector<PartitionGroup> ReadGroups(Connection& connection, const std::string& source, const std::string& field)
{
    auto result = connection.Query("SELECT " + field + ", count(*) FROM read_parquet(" + SqlLiteral(source) +
                                   ") GROUP BY " + field + " ORDER BY " + field);
    if (result->HasError())
    {
        throw IOException("Read ROOT index partition groups: " + result->GetError());
    }
    std::vector<PartitionGroup> groups;
    for (const auto& row : *result)
    {
        const auto value = row.GetBaseValue(0);
        if (value.IsNull())
        {
            throw IOException("NULL partition key in ROOT index: " + source);
        }
        groups.push_back({value.ToString(), row.GetBaseValue(1).GetValue<uint64_t>()});
    }
    return groups;
}

iceberg::PartitionValues PartitionValue(const std::string& value)
{
    return iceberg::PartitionValues(iceberg::Literal::String(value));
}

std::vector<RootIcebergPart> SplitPart(Connection& connection, const std::string& table, const std::string& source,
                                      const std::string& field)
{
    const auto groups = ReadGroups(connection, source, field);
    if (groups.empty())
    {
        return {{source, iceberg::PartitionValues(iceberg::Literal::Null(iceberg::string()))}};
    }
    if (groups.size() == 1)
    {
        return {{source, PartitionValue(groups.front().value)}};
    }

    const fs::path directory = source + ".partitioned";
    const fs::path pending = directory.string() + ".pending";
    const auto source_hash = FileContentFingerprint(source);
    nlohmann::json receipt = {{"source", source_hash}, {"field", field}, {"parts", nlohmann::json::array()}};
    const bool resumed = fs::is_directory(directory);
    if (resumed)
    {
        std::ifstream input(directory / "receipt.json");
        if (!input)
        {
            throw IOException("Missing ROOT partition checkpoint receipt");
        }
        input >> receipt;
        if (receipt.at("source") != nlohmann::json(source_hash) ||
            receipt.at("field") != nlohmann::json(field) ||
            receipt.at("parts").size() != groups.size())
        {
            throw IOException("ROOT partition checkpoint differs from source");
        }
    }
    else
    {
        fs::remove_all(pending);
        if (!fs::create_directory(pending))
        {
            throw IOException("Cannot create ROOT partition checkpoint");
        }
    }

    std::vector<RootIcebergPart> parts;
    parts.reserve(groups.size());
    for (size_t i = 0; i < groups.size(); ++i)
    {
        const auto filename = "part-" + std::to_string(i) + ".parquet";
        const auto& group = groups[i];
        const auto path = (resumed ? directory : pending) / filename;
        if (!resumed)
        {
            auto result = connection.Query("COPY (SELECT " + RootIndexParquetProjection(table) + " FROM read_parquet(" +
                                           SqlLiteral(source) + ") WHERE " + field + "=" + SqlLiteral(group.value) +
                                           ") TO " + SqlLiteral(path.string()) +
                                           " (FORMAT PARQUET, COMPRESSION ZSTD, ROW_GROUP_SIZE 262144, " +
                                           RootIndexFieldIdsSQL(table) + ")");
            if (result->HasError())
            {
                throw IOException("Write ROOT index partition: " + result->GetError());
            }
        }
        const auto written = ReadGroups(connection, path.string(), field);
        if (written.size() != 1 || written.front().value != group.value || written.front().rows != group.rows)
        {
            throw IOException("ROOT index partition contents differ from source: " + path.string());
        }
        const nlohmann::json part = {{"value", group.value}, {"rows", group.rows},
                                     {"checksum", FileContentFingerprint(path.string())}};
        if (resumed)
        {
            if (receipt.at("parts").at(i) != part)
            {
                throw IOException("ROOT partition checkpoint checksum mismatch");
            }
        }
        else
        {
            receipt["parts"].push_back(part);
        }
        parts.push_back({(directory / filename).string(), PartitionValue(group.value)});
    }
    if (!resumed)
    {
        std::ofstream output(pending / "receipt.json", std::ios::binary);
        output << receipt.dump() << '\n';
        output.close();
        if (!output)
        {
            throw IOException("Cannot write ROOT partition checkpoint receipt");
        }
        fs::rename(pending, directory);
    }
    return parts;
}

} // namespace

std::vector<RootIcebergPart> PrepareRootIndexPartitions(ClientContext& context, const std::string& table,
                                                       const std::vector<std::string>& sources)
{
    std::vector<RootIcebergPart> parts;
    const auto* field = RootIndexPartitionField(table);
    if (!field)
    {
        for (const auto& source : sources)
        {
            parts.push_back({source, {}});
        }
        return parts;
    }
    Connection connection(*context.db);
    for (const auto& source : sources)
    {
        auto split = SplitPart(connection, table, source, field->name);
        for (auto& part : split)
        {
            parts.push_back(std::move(part));
        }
    }
    return parts;
}

} // namespace duckdb::rootlake
