#include "root4duckdb/dataset/root_dataset_catalog.hpp"

#include "root4duckdb/iceberg/root_iceberg_catalog.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/reader/root_offset_types.hpp"

#include "duckdb/main/connection.hpp"

#include <filesystem>
#include <optional>
#include <sstream>
#include <set>
#include <utility>


namespace duckdb::rootlake
{

void ConfigureRootDatasetCatalogOptions(TypedKwargs& options)
{
    options.Add("snapshot_id", LogicalType::VARCHAR);
}


namespace
{

bool IsInternalIcebergRelation(const std::string& source);
bool IsIndexedNumericType(const LogicalType& type);
std::vector<std::string> SplitIndexNames(const std::string& signature);
std::vector<SchemaBinding> LoadSchemaBindings(ClientContext& context,
                                              const CatalogSources& sources,
                                              const std::string& logical_path,
                                              const std::string& schema_label,
                                              const std::string& access_label,
                                              const std::string& physical_snapshot);

} // namespace

std::string CatalogRelationSQL(const std::string& source, bool sql_tables)
{
    if (!sql_tables || !IsInternalIcebergRelation(source))
    {
        throw InvalidInputException("Expected native ROOT Iceberg metadata relation");
    }
    return source;
}

std::string CatalogIndexRelationSQL(const CatalogSources& sources, const std::string& table,
                                    const std::vector<SchemaBinding>& schemas, const std::string& physical_snapshot)
{
    if (table != "files" && table != "baskets")
    {
        throw InvalidInputException("Unknown ROOT index relation: " + table);
    }
    if (!sources.pinned_iceberg)
    {
        throw InvalidInputException("Expected native ROOT Iceberg catalog");
    }
    std::set<std::string> unique;
    for (const auto& schema : schemas)
    {
        unique.insert(schema.column_id);
    }
    const std::vector<std::string> columns(unique.begin(), unique.end());
    const auto snapshot = table == "files" ? sources.native_files_snapshot : sources.native_baskets_snapshot;
    if (!sources.native_membership_snapshot)
    {
        return RootIcebergRelation(sources.native_catalog, table, snapshot, columns, physical_snapshot);
    }
    const auto generation = physical_snapshot.empty() ? sources.snapshot_id : physical_snapshot;
    const auto physical = RootIcebergRelation(sources.native_catalog, table, snapshot, columns, {},
                                              sources.native_physical_snapshots);
    const auto members = RootIcebergRelation(sources.native_catalog, "generation_sources",
                                             sources.native_membership_snapshot, columns, generation);
    return "(SELECT p.* REPLACE (g.snapshot_id AS snapshot_id,g.event_base AS event_base" +
           std::string(table == "files" ? ",g.dataset_id AS dataset_id" : "") + ") FROM " +
           physical + " p JOIN " + members + " g ON p.file_id=g.file_id AND p.column_id=g.column_id "
           "AND p.snapshot_id=g.physical_snapshot_id)";
}

RootDatasetCatalog::RootDatasetCatalog(ClientContext& context_p, const std::string& catalog_path,
                                       const named_argument_map_t& parameters)
    : context(context_p)
{
    sources = ResolveSources(catalog_path, parameters);
}

RootDatasetCatalog::RootDatasetCatalog(ClientContext& context_p, CatalogSources sources_p)
    : context(context_p), sources(std::move(sources_p))
{
}

const CatalogSources& RootDatasetCatalog::Sources() const
{
    return sources;
}

std::string RootDatasetCatalog::PathSnapshot(const std::string& logical_path) const
{
    if (sources.path_sources.empty() || sources.snapshot_id.empty())
    {
        return sources.snapshot_id;
    }
    Connection connection(*context.db);
    auto result = connection.Query("SELECT DISTINCT physical_snapshot_id FROM " + sources.path_sources +
                                   " WHERE root_snapshot_id=" + SqlLiteral(sources.snapshot_id) +
                                   " AND logical_path=" + SqlLiteral(logical_path));
    EnsureQueryOK(*result, "resolve indexed ROOT path origin");
    if (sources.native_membership_snapshot && result->RowCount() > 0)
    {
        return sources.snapshot_id;
    }
    if (result->RowCount() == 1)
    {
        return result->Fetch()->GetValue(0, 0).ToString();
    }
    if (result->RowCount() > 1)
    {
        throw IOException("Conflicting ROOT path origins: " + logical_path);
    }
    auto generation = connection.Query("SELECT count(*) FROM " + sources.path_sources +
                                       " WHERE root_snapshot_id=" + SqlLiteral(sources.snapshot_id));
    EnsureQueryOK(*generation, "validate indexed ROOT generation");
    const auto rows = generation->Fetch();
    if (!rows || rows->size() != 1)
    {
        throw IOException("ROOT path generation lookup returned no result");
    }
    if (rows->GetValue(0, 0).GetValue<uint64_t>() != 0)
    {
        throw InvalidInputException("ROOT path is absent from selected generation: " + logical_path);
    }
    return sources.snapshot_id;
}

DatasetSchemaSet RootDatasetCatalog::LoadSchemas(const std::string& logical_path) const
{
    auto schemas = LoadSchemaBindings(context, sources, logical_path, "load ROOT schema metadata",
                                      "load ROOT access plan", PathSnapshot(logical_path));
    if (schemas.empty())
    {
        throw InvalidInputException("Logical path is absent from catalog: " + logical_path);
    }
    std::optional<std::string> common_type;
    std::optional<std::string> common_signature;
    DatasetSchemaSet result;
    for (auto& schema : schemas)
    {
        if (schema.expected_levels.empty())
        {
            throw InvalidInputException("Empty access plan for schema " + schema.schema_id);
        }
        const auto canonical_signature = IndexSignature(schema.expected_levels);
        if (!schema.index_signature.empty() && schema.index_signature != canonical_signature)
        {
            throw InvalidInputException("Catalog index signature disagrees with access levels for schema " +
                                        schema.schema_id);
        }
        schema.index_signature = canonical_signature;
        if (!common_type)
        {
            common_type = schema.root_type;
        }
        if (!common_signature)
        {
            common_signature = schema.index_signature;
        }
        if (*common_type != schema.root_type)
        {
            throw InvalidInputException("Catalog contains incompatible ROOT leaf types for " + logical_path);
        }
        if (*common_signature != schema.index_signature)
        {
            throw InvalidInputException("Catalog contains incompatible vector nesting for " + logical_path);
        }
        result.lookup[schema.schema_id] = result.schemas.size();
        result.schemas.push_back(std::move(schema));
    }
    result.index_names = SplitIndexNames(*common_signature);
    result.value_type = RootTypeToLogicalType(*common_type);
    if (!IsIndexedNumericType(result.value_type))
    {
        throw NotImplementedException("The indexed lakehouse path requires a primitive numeric leaf; "
                                      "unsupported leaf type: " +
                                      *common_type);
    }
    return result;
}

std::vector<SchemaBinding> RootDatasetCatalog::LoadPathSchemas(const std::string& logical_path, LogicalType& value_type,
                                                               std::unordered_map<std::string, idx_t>& lookup) const
{
    auto schemas = LoadSchemaBindings(context, sources, logical_path, "load predicate ROOT schema metadata",
                                      "load predicate ROOT access plan", PathSnapshot(logical_path));
    if (schemas.empty())
    {
        throw InvalidInputException("Predicate path is absent from the catalog snapshot: " + logical_path);
    }
    std::optional<std::string> common_type;
    for (idx_t i = 0; i < schemas.size(); ++i)
    {
        const auto& schema = schemas[i];
        if (!common_type)
        {
            common_type = schema.root_type;
        }
        if (*common_type != schema.root_type)
        {
            throw InvalidInputException("Predicate path has incompatible ROOT leaf types: " + logical_path);
        }
        lookup[schema.schema_id] = i;
    }
    if (!common_type)
    {
        throw NotImplementedException("Path predicates require a numeric indexed leaf: " + logical_path);
    }
    value_type = RootTypeToLogicalType(*common_type);
    if (!IsIndexedNumericType(value_type))
    {
        throw NotImplementedException("Path predicates require a primitive numeric indexed leaf: " + logical_path);
    }
    return schemas;
}

namespace
{

namespace fs = std::filesystem;

bool IsInternalIcebergRelation(const std::string& source)
{
    if (source.rfind("root_iceberg_metadata_scan(", 0) == 0)
    {
        return source.size() >= 2 && source.back() == ')';
    }
    return source.rfind("(SELECT ", 0) == 0 &&
           source.find(" FROM root_iceberg_metadata_scan(") != std::string::npos &&
           source.size() >= 2 && source.back() == ')';
}

bool IsIndexedNumericType(const LogicalType& type)
{
    switch (type.id())
    {
    case LogicalTypeId::BOOLEAN:
    case LogicalTypeId::TINYINT:
    case LogicalTypeId::UTINYINT:
    case LogicalTypeId::SMALLINT:
    case LogicalTypeId::USMALLINT:
    case LogicalTypeId::INTEGER:
    case LogicalTypeId::UINTEGER:
    case LogicalTypeId::BIGINT:
    case LogicalTypeId::UBIGINT:
    case LogicalTypeId::FLOAT:
    case LogicalTypeId::DOUBLE:
        return true;
    default:
        return false;
    }
}

std::vector<std::string> SplitIndexNames(const std::string& signature)
{
    std::vector<std::string> result;
    std::stringstream stream(signature);
    std::string name;
    while (std::getline(stream, name, ','))
    {
        if (!name.empty())
        {
            result.push_back(name);
        }
    }
    return result;
}

std::vector<PathLevel> LoadAccessPlan(Connection& connection, const std::string& access_relation,
                                      const std::string& access_plan_id, const std::string& label)
{
    auto result = connection.Query("SELECT DISTINCT field_name, root_type, offset_in_parent, cumulative_offset, "
                                   "is_pointer, is_container, is_primitive, is_string, is_fixed_array, "
                                   "array_length, COALESCE(array_dimensions, ''), element_size FROM " +
                                   access_relation + " WHERE access_plan_id=" + SqlLiteral(access_plan_id) +
                                   " ORDER BY level_no");
    EnsureQueryOK(*result, label);
    std::vector<PathLevel> levels;
    levels.reserve(result->RowCount());
    for (const auto& row : *result)
    {
        PathLevel level;
        level.name = row.GetBaseValue(0).ToString();
        level.type = row.GetBaseValue(1).ToString();
        level.offset_in_parent = row.GetBaseValue(2).GetValue<int64_t>();
        level.cumulative_offset = row.GetBaseValue(3).GetValue<int64_t>();
        level.is_pointer = row.GetBaseValue(4).GetValue<bool>();
        level.is_container = row.GetBaseValue(5).GetValue<bool>();
        level.is_primitive = row.GetBaseValue(6).GetValue<bool>();
        level.is_string = row.GetBaseValue(7).GetValue<bool>();
        level.is_fixed_array = row.GetBaseValue(8).GetValue<bool>();
        level.fixed_array_length = row.GetBaseValue(9).GetValue<uint64_t>();
        const auto dimensions = row.GetBaseValue(10).ToString();
        if (!dimensions.empty())
        {
            std::stringstream dimension_stream(dimensions);
            std::string dimension;
            while (std::getline(dimension_stream, dimension, 'x'))
            {
                if (!dimension.empty())
                {
                    level.array_dimensions.push_back(static_cast<uint32_t>(std::stoul(dimension)));
                }
            }
        }
        level.element_size = row.GetBaseValue(11).GetValue<uint32_t>();
        levels.push_back(std::move(level));
    }
    return levels;
}

std::vector<SchemaBinding> LoadSchemaBindings(ClientContext& context, const CatalogSources& sources,
                                              const std::string& logical_path, const std::string& schema_label,
                                              const std::string& access_label, const std::string& physical_snapshot)
{
    Connection connection(*context.db);
    const auto schema_relation = CatalogRelationSQL(sources.schemas, sources.sql_tables);
    const auto access_relation = CatalogRelationSQL(sources.access, sources.sql_tables);
    std::string filter = " WHERE logical_path=" + SqlLiteral(logical_path);
    if (sources.native_membership_snapshot)
    {
        auto columns = connection.Query("SELECT DISTINCT column_id FROM " + schema_relation + filter);
        EnsureQueryOK(*columns, "resolve ROOT membership columns");
        std::vector<std::string> ids;
        for (const auto& row : *columns) ids.push_back(row.GetBaseValue(0).ToString());
        if (ids.empty()) return {};
        const auto membership = RootIcebergRelation(sources.native_catalog, "generation_sources",
                                                    sources.native_membership_snapshot, ids, physical_snapshot);
        filter += " AND column_id IN (SELECT DISTINCT column_id FROM " + membership +
                  " WHERE logical_path=" + SqlLiteral(logical_path) + ")";
    }
    else if (!sources.path_sources.empty() && !physical_snapshot.empty())
    {
        std::vector<SchemaBinding> candidates;
        if (sources.pinned_iceberg)
        {
            auto columns = connection.Query("SELECT DISTINCT column_id FROM " + schema_relation + filter);
            EnsureQueryOK(*columns, "resolve ROOT column IDs for partition pruning");
            for (const auto& row : *columns)
            {
                SchemaBinding schema;
                schema.column_id = row.GetBaseValue(0).ToString();
                candidates.push_back(std::move(schema));
            }
            if (candidates.empty())
            {
                return {};
            }
        }
        filter += " AND column_id IN (SELECT DISTINCT column_id FROM " +
                  CatalogIndexRelationSQL(sources, "files", candidates, physical_snapshot) +
                  " WHERE snapshot_id=" + SqlLiteral(physical_snapshot) + ")";
    }
    auto result = connection.Query("SELECT DISTINCT schema_id, column_id, root_class, root_type, "
                                   "access_plan_id, COALESCE(index_signature, '') AS index_signature FROM " +
                                   schema_relation + filter + " ORDER BY schema_id");
    EnsureQueryOK(*result, schema_label);
    std::vector<SchemaBinding> schemas;
    schemas.reserve(result->RowCount());
    for (const auto& row : *result)
    {
        SchemaBinding schema;
        schema.schema_id = row.GetBaseValue(0).ToString();
        schema.column_id = row.GetBaseValue(1).ToString();
        schema.root_class = row.GetBaseValue(2).ToString();
        schema.root_type = row.GetBaseValue(3).ToString();
        schema.access_plan_id = row.GetBaseValue(4).ToString();
        schema.index_signature = row.GetBaseValue(5).ToString();
        schema.expected_levels = LoadAccessPlan(connection, access_relation, schema.access_plan_id, access_label);
        schemas.push_back(std::move(schema));
    }
    return schemas;
}

} // namespace

CatalogSources RootDatasetCatalog::ResolveSources(const std::string& catalog_path,
                                                  const named_argument_map_t& parameters) const
{
    CatalogSources resolved_sources;
    if (IsRootIcebergCatalog(catalog_path))
    {
        Connection connection(*context.db);
        const auto commits = RootIcebergRelation(catalog_path, "commits");
        const auto pinned = parameters.find("snapshot_id");
        std::string root_snapshot;
        if (pinned != parameters.end())
        {
            root_snapshot = pinned->second.ToString();
        }
        auto latest = connection.Query(
            "SELECT root_snapshot_id FROM " + commits + " WHERE state='COMMITTED'" +
            (root_snapshot.empty() ? std::string() : " AND root_snapshot_id=" + SqlLiteral(root_snapshot)) +
            " ORDER BY committed_at_ns DESC LIMIT 1");
        EnsureQueryOK(*latest, "resolve committed Iceberg ROOT index");
        if (latest->RowCount() != 1)
        {
            throw IOException("Requested ROOT Iceberg index generation is not committed");
        }
        resolved_sources.snapshot_id = latest->Fetch()->GetValue(0, 0).ToString();
        const auto snapshots = RootIcebergRelation(catalog_path, "snapshots");
        auto manifest = connection.Query("SELECT table_name, iceberg_snapshot_id FROM " + snapshots +
                                         " WHERE root_snapshot_id=" + SqlLiteral(resolved_sources.snapshot_id));
        EnsureQueryOK(*manifest, "resolve native Iceberg snapshot mapping");
        std::unordered_map<std::string, int64_t> versions;
        for (const auto& row : *manifest)
        {
            const auto name = row.GetBaseValue(0).ToString();
            const auto version = row.GetBaseValue(1).GetValue<int64_t>();
            if (version <= 0 || !versions.emplace(name, version).second)
            {
                throw IOException("Invalid Iceberg metadata snapshot mapping: " + name);
            }
        }
        for (const auto& required : {"files", "schemas", "access", "baskets"})
        {
            if (!versions.count(required))
            {
                throw IOException("Committed ROOT index has incomplete Iceberg table snapshots");
            }
        }
        resolved_sources.native_catalog = catalog_path;
        resolved_sources.native_files_snapshot = versions.at("files");
        resolved_sources.native_baskets_snapshot = versions.at("baskets");
        resolved_sources.schemas = RootIcebergRelation(catalog_path, "schemas", versions.at("schemas"));
        resolved_sources.access = RootIcebergRelation(catalog_path, "access", versions.at("access"));
        if (versions.count("path_sources"))
        {
            resolved_sources.path_sources =
                RootIcebergRelation(catalog_path, "path_sources", versions.at("path_sources"));
        }
        if (versions.count("generation_sources"))
        {
            if (!versions.count("path_sources"))
            {
                throw IOException("ROOT generation has membership but no path lineage");
            }
            resolved_sources.native_membership_snapshot = versions.at("generation_sources");
            auto origins = connection.Query("SELECT DISTINCT physical_snapshot_id FROM " +
                                            resolved_sources.path_sources +
                                            " WHERE root_snapshot_id=" + SqlLiteral(resolved_sources.snapshot_id));
            EnsureQueryOK(*origins, "resolve ROOT generation physical fragments");
            for (const auto& row : *origins)
            {
                const auto origin = row.GetBaseValue(0).ToString();
                if (origin.empty()) throw IOException("Empty ROOT physical fragment generation");
                resolved_sources.native_physical_snapshots.push_back(origin);
            }
            if (resolved_sources.native_physical_snapshots.empty())
            {
                throw IOException("Committed ROOT generation has no physical fragments");
            }
        }
        resolved_sources.sql_tables = true;
        resolved_sources.pinned_iceberg = true;
        return resolved_sources;
    }
    throw InvalidInputException("Not a native ROOT Iceberg catalog: " + catalog_path +
                                "; build a new catalog with root_build_index");
}

} // namespace duckdb::rootlake
