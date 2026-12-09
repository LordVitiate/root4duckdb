#include "root4duckdb/iceberg/root_iceberg_internal.hpp"
#include "root4duckdb/core/root_diagnostic_types.hpp"

#include "duckdb/common/arrow/arrow_converter.hpp"
#include "duckdb/common/identifier.hpp"
#include "duckdb/function/table/arrow.hpp"
#include "duckdb/function/table_function.hpp"
#include "iceberg/data/file_scan_task_reader.h"
#include "iceberg/expression/expressions.h"
#include "iceberg/name_mapping.h"
#include "iceberg/schema.h"
#include "iceberg/table.h"
#include "iceberg/table_scan.h"
#include "iceberg/type.h"

#include <cstdio>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

namespace duckdb::rootlake::iceberg_internal
{
namespace
{

void TraceIcebergScan(const char* stage)
{
    static const bool enabled = RootDiagnosticEnabled("ROOT4DUCKDB_ICEBERG_TRACE");
    if (enabled)
    {
        std::fprintf(stderr, "[ROOT4DUCKDB][ICEBERG_SCAN] %s\n", stage);
        std::fflush(stderr);
    }
}

LogicalType ToDuckType(iceberg::TypeId type)
{
    switch (type)
    {
    case iceberg::TypeId::kBoolean: return LogicalType::BOOLEAN;
    case iceberg::TypeId::kInt: return LogicalType::INTEGER;
    case iceberg::TypeId::kLong: return LogicalType::BIGINT;
    case iceberg::TypeId::kFloat: return LogicalType::FLOAT;
    case iceberg::TypeId::kDouble: return LogicalType::DOUBLE;
    case iceberg::TypeId::kString: return LogicalType::VARCHAR;
    case iceberg::TypeId::kBinary: return LogicalType::BLOB;
    default: throw NotImplementedException("Unsupported ROOT index Iceberg field type");
    }
}

using ScanTasks = std::vector<std::shared_ptr<iceberg::FileScanTask>>;

class IcebergTaskStream final : public ArrowArrayStreamWrapper
{
  public:
    IcebergTaskStream(std::unique_ptr<iceberg::FileScanTaskReader> reader_p, ScanTasks tasks_p)
        : reader(std::move(reader_p)), tasks(std::move(tasks_p))
    {
    }

    ~IcebergTaskStream() override { Close(); }

    shared_ptr<ArrowArrayWrapper> GetNextChunk() override
    {
        for (;;)
        {
            if (!active.release)
            {
                if (next == tasks.size())
                {
                    return make_shared_ptr<ArrowArrayWrapper>();
                }
                const auto& task = tasks.at(next++);
                if (!task || !task->data_file())
                {
                    throw IOException("Invalid Iceberg metadata scan task");
                }
                TraceIcebergScan("open file begin");
                active = Take(reader->Open(*task), "open Iceberg metadata file");
                TraceIcebergScan("open file end");
                if (!active.release || !active.get_next)
                {
                    throw IOException("Iceberg returned an invalid Arrow stream");
                }
            }
            TraceIcebergScan("next batch begin");
            auto chunk = make_shared_ptr<ArrowArrayWrapper>();
            int result;
            try
            {
                result = active.get_next(&active, &chunk->arrow_array);
            }
            catch (const std::exception& error)
            {
                TraceIcebergScan(error.what());
                throw;
            }
            if (result != 0)
            {
                const char* error = active.get_last_error ? active.get_last_error(&active) : nullptr;
                TraceIcebergScan(error ? error : "unknown Arrow error");
                throw IOException("Read Iceberg metadata batch: " + std::string(error ? error : "unknown Arrow error"));
            }
            TraceIcebergScan("next batch end");
            if (!chunk->arrow_array.release)
            {
                Close();
                continue;
            }
            if (chunk->arrow_array.length != 0)
            {
                return chunk;
            }
        }
    }

  private:
    void Close() noexcept
    {
        if (active.release)
        {
            TraceIcebergScan("release stream begin");
            active.release(&active);
            TraceIcebergScan("release stream end");
        }
        active = {};
    }

    std::unique_ptr<iceberg::FileScanTaskReader> reader;
    ScanTasks tasks;
    size_t next = 0;
    ArrowArrayStream active{};
};

class IcebergScanFactory final : public ArrowScanFactory
{
  public:
    IcebergScanFactory(ClientContext& context_p, std::shared_ptr<iceberg::Schema> schema_p,
                       std::shared_ptr<iceberg::Table> table_p, ScanTasks tasks_p)
        : context(context_p), schema(std::move(schema_p)), table(std::move(table_p)), tasks(std::move(tasks_p))
    {
        for (const auto& field : schema->fields())
        {
            types.push_back(ToDuckType(field.type()->type_id()));
            names.emplace_back(field.name());
        }
    }

    void GetSchema(ArrowSchema& output) override
    {
        ClientProperties options;
        options.client_context = &context;
        TraceIcebergScan("convert schema begin");
        ArrowConverter::ToArrowSchema(&output, types, names, options);
        TraceIcebergScan("convert schema end");
    }

    unique_ptr<ArrowArrayStreamWrapper> ProduceStream(ArrowStreamParameters& parameters) override
    {
        TraceIcebergScan("produce stream begin");
        std::vector<iceberg::SchemaField> fields;
        for (const auto& name : parameters.projected_columns.columns)
        {
            const auto field = Take(schema->FindFieldByName(name), "resolve Iceberg projected field");
            if (!field)
            {
                throw IOException("Missing Iceberg projected field: " + name);
            }
            fields.push_back(field->get());
        }
        if (fields.empty())
        {
            if (schema->fields().empty())
            {
                throw IOException("ROOT index Iceberg schema has no fields");
            }
            fields.push_back(schema->fields().front());
        }
        auto projection = Take(iceberg::Schema::Make(std::move(fields), schema->schema_id(), std::vector<int32_t>{}),
                               "project Iceberg metadata fields");
        iceberg::FileScanTaskReader::Options options;
        options.io = table->io();
        options.table_schema = schema;
        options.projected_schema = std::shared_ptr<iceberg::Schema>(std::move(projection));
        options.schemas = table->metadata()->schemas;
        options.name_mapping = std::shared_ptr<iceberg::NameMapping>(
            Take(iceberg::CreateMapping(*schema), "resolve ROOT index name mapping"));
        TraceIcebergScan("make task reader begin");
        auto reader = Take(iceberg::FileScanTaskReader::Make(std::move(options)), "create Iceberg metadata reader");
        TraceIcebergScan("make task reader end");
        return make_uniq<IcebergTaskStream>(std::move(reader), tasks);
    }

  private:
    ClientContext& context;
    std::shared_ptr<iceberg::Schema> schema;
    std::shared_ptr<iceberg::Table> table;
    ScanTasks tasks;
    vector<LogicalType> types;
    vector<string> names;
};

unique_ptr<FunctionData> BindMetadataScan(ClientContext& context, TableFunctionBindInput& input,
                                          vector<LogicalType>& types, vector<Identifier>& names)
{
    const auto catalog_path = input.inputs[0].GetValue<std::string>();
    const auto table_name = input.inputs[1].GetValue<std::string>();
    const auto snapshot_id = input.inputs[2].GetValue<int64_t>();
    TraceIcebergScan("open catalog begin");
    auto catalog = OpenCatalog(catalog_path);
    TraceIcebergScan("open catalog end");
    const iceberg::TableIdentifier identifier{iceberg::Namespace{{"root_index"}}, table_name};
    auto table = Take(catalog->LoadTable(identifier), "load Iceberg metadata table");
    TraceIcebergScan("load table end");
    auto builder = Take(table->NewScan(), "create Iceberg metadata scan");
    if (snapshot_id != 0)
    {
        builder->UseSnapshot(snapshot_id);
    }
    std::shared_ptr<iceberg::Expression> filter;
    std::vector<iceberg::Literal> columns;
    for (const auto& value : ListValue::GetChildren(input.inputs[3]))
    {
        columns.push_back(iceberg::Literal::String(value.GetValue<std::string>()));
    }
    if (!columns.empty())
    {
        filter = iceberg::Expressions::In("column_id", std::move(columns));
    }
    std::vector<iceberg::Literal> origins;
    for (const auto& value : ListValue::GetChildren(input.inputs[4]))
    {
        origins.push_back(iceberg::Literal::String(value.GetValue<std::string>()));
    }
    if (!origins.empty())
    {
        auto generation = iceberg::Expressions::In("snapshot_id", std::move(origins));
        filter = filter ? iceberg::Expressions::And(std::move(filter), std::move(generation)) : generation;
    }
    if (filter)
    {
        builder->Filter(std::move(filter));
    }
    auto scan = Take(builder->Build(), "build Iceberg metadata scan");
    auto schema = Take(scan->schema(), "resolve Iceberg metadata schema");
    TraceIcebergScan("plan files begin");
    auto tasks = Take(scan->PlanFiles(), "plan Iceberg metadata scan");
    TraceIcebergScan("plan files end");
    auto factory = make_shared_ptr<IcebergScanFactory>(context, std::move(schema), std::move(table), std::move(tasks));
    auto data = make_uniq<ArrowScanFunctionData>(std::move(factory));
    data->factory->GetSchema(data->schema_root.arrow_schema);
    TraceIcebergScan("populate DuckDB schema begin");
    ArrowTableFunction::PopulateArrowTableSchema(context, data->arrow_table, data->schema_root.arrow_schema);
    TraceIcebergScan("populate DuckDB schema end");
    names = StringsToIdentifiers(data->arrow_table.GetNames());
    types = data->arrow_table.GetTypes();
    data->all_types = types;
    TraceIcebergScan("bind end");
    return data;
}

unique_ptr<GlobalTableFunctionState> InitMetadataGlobal(ClientContext& context, TableFunctionInitInput& input)
{
    TraceIcebergScan("global init begin");
    auto state = ArrowTableFunction::ArrowScanInitGlobal(context, input);
    TraceIcebergScan("global init end");
    return state;
}

unique_ptr<LocalTableFunctionState> InitMetadataLocal(ExecutionContext& context, TableFunctionInitInput& input,
                                                       GlobalTableFunctionState* global)
{
    TraceIcebergScan("local init begin");
    auto state = ArrowTableFunction::ArrowScanInitLocal(context, input, global);
    TraceIcebergScan("local init end");
    return state;
}

void ScanMetadata(ClientContext& context, TableFunctionInput& input, DataChunk& output)
{
    TraceIcebergScan("DuckDB scan begin");
    ArrowTableFunction::ArrowScanFunction(context, input, output);
    TraceIcebergScan("DuckDB scan end");
}

} // namespace

void RegisterRootIcebergMetadataScan(ExtensionLoader& loader)
{
    TableFunction function("root_iceberg_metadata_scan",
                           {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::BIGINT,
                            LogicalType::LIST(LogicalType::VARCHAR), LogicalType::LIST(LogicalType::VARCHAR)},
                           ScanMetadata, BindMetadataScan, InitMetadataGlobal, InitMetadataLocal);
    function.projection_pushdown = true;
    function.parallelism = TableFunctionParallelism::SEQUENTIAL;
    loader.RegisterFunction(function);
}

} // namespace duckdb::rootlake::iceberg_internal
