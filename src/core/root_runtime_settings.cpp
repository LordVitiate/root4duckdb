#include "root4duckdb/core/root_runtime_settings.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/storage/buffer_manager.hpp"

#include <algorithm>
#include <cstdio>

namespace duckdb::rootlake
{

static idx_t ReadUnsignedSetting(ClientContext& context, const string& name, idx_t fallback)
{
    Value value;
    if (context.TryGetCurrentSetting(Identifier(name), value))
    {
        return value.GetValue<idx_t>();
    }
    return fallback;
}

RootRuntimeSettings RootRuntimeSettings::From(ClientContext& context)
{
    RootRuntimeSettings out;
    const auto& config = DBConfig::GetConfig(context);
    const auto configured_threads =
        config.options.maximum_threads == DConstants::INVALID_INDEX ? idx_t(1) : config.options.maximum_threads;
    out.threads = std::max<idx_t>(1, configured_threads);
    const auto file_cap = ReadUnsignedSetting(context, "root_max_in_flight_files", 0);
    out.max_in_flight_files = file_cap == 0 ? out.threads : file_cap;
    auto& buffer_manager = BufferManager::GetBufferManager(context);
    const auto max_memory = buffer_manager.GetMaxMemory();
    const auto used_memory = buffer_manager.GetUsedMemory();
    out.available_memory_bytes = max_memory > used_memory ? max_memory - used_memory : 0;
    out.estimated_worker_bytes = 192ULL * 1024ULL * 1024ULL;
    out.bloom_bytes = 64U * 1024U;
    return out;
}

idx_t RootRuntimeSettings::ResolveWorkers(const char* operation, idx_t work_units, idx_t requested_threads,
                                         idx_t file_cap, idx_t memory_budget, idx_t reader_bytes) const
{
    if (work_units == 0)
    {
        return 1;
    }
    if (reader_bytes == 0)
    {
        throw InvalidInputException("ROOT %s: estimated reader memory must be positive", operation);
    }
    const auto requested = requested_threads == 0 ? threads : requested_threads;
    const auto files = file_cap == 0 ? max_in_flight_files : std::min(file_cap, max_in_flight_files);
    const auto budget = memory_budget == 0 ? available_memory_bytes : std::min(memory_budget, available_memory_bytes);
    const auto memory_workers = budget / reader_bytes;
    if (memory_workers == 0)
    {
        throw InvalidInputException("ROOT %s: available reader budget %llu bytes cannot admit one estimated worker "
                                    "(%llu bytes); increase memory_limit or reader budget",
                                    operation, static_cast<unsigned long long>(budget),
                                    static_cast<unsigned long long>(reader_bytes));
    }
    const auto effective = std::min({requested, threads, files, memory_workers, work_units});
    if (effective < std::min(requested, work_units) || requested > threads ||
        max_in_flight_files > threads || (file_cap != 0 && (file_cap > max_in_flight_files || file_cap > threads)) ||
        (memory_budget != 0 && memory_budget > available_memory_bytes))
    {
        std::fprintf(stderr, "[ROOT4DUCKDB][WARN][RESOURCE_LIMIT] operation=%s requested_threads=%llu "
                             "duckdb_threads=%llu root_file_cap=%llu operation_file_cap=%llu work_units=%llu "
                             "available_memory_bytes=%llu requested_memory_budget_bytes=%llu "
                             "effective_memory_budget_bytes=%llu estimated_worker_bytes=%llu memory_workers=%llu "
                             "effective_workers=%llu (memory is an admission estimate, not a process RSS limit)\n",
                     operation, static_cast<unsigned long long>(requested), static_cast<unsigned long long>(threads),
                     static_cast<unsigned long long>(max_in_flight_files), static_cast<unsigned long long>(file_cap),
                     static_cast<unsigned long long>(work_units),
                     static_cast<unsigned long long>(available_memory_bytes),
                     static_cast<unsigned long long>(memory_budget), static_cast<unsigned long long>(budget),
                     static_cast<unsigned long long>(reader_bytes), static_cast<unsigned long long>(memory_workers),
                     static_cast<unsigned long long>(effective));
    }
    return effective;
}

void RegisterRootRuntimeSettings(ExtensionLoader& loader)
{
    auto& config = DBConfig::GetConfig(loader.GetDatabaseInstance());
    config.AddExtensionOption("root_structural_aggregate",
                              "ROOT structural GROUP BY selection: auto, on (eligible plans), off",
                              LogicalType::VARCHAR, Value("auto"));
    config.AddExtensionOption("root_max_in_flight_files",
                              "Maximum concurrently open ROOT files; 0 derives the value from SET threads",
                              LogicalType::UBIGINT, Value::UBIGINT(0));
}

} // namespace duckdb::rootlake
