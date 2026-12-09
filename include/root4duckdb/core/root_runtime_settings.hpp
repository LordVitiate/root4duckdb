#ifndef ROOT4DUCKDB_CORE_ROOT_RUNTIME_SETTINGS_HPP
#define ROOT4DUCKDB_CORE_ROOT_RUNTIME_SETTINGS_HPP

#include "duckdb/common/types/value.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/extension/extension_loader.hpp"

#include <cstdint>

namespace duckdb::rootlake
{

struct RootRuntimeSettings
{
    idx_t threads = 1;
    idx_t max_in_flight_files = 1;
    idx_t available_memory_bytes = 0;
    idx_t estimated_worker_bytes = 0;
    uint32_t bloom_bytes = 0;

    static RootRuntimeSettings From(ClientContext& context);
    idx_t ResolveWorkers(const char* operation, idx_t work_units, idx_t requested_threads,
                         idx_t file_cap, idx_t memory_budget, idx_t reader_bytes) const;
};

/// Registers extension-wide ROOT execution settings.
void RegisterRootRuntimeSettings(ExtensionLoader& loader);

} // namespace duckdb::rootlake

#endif
