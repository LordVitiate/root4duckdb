#ifndef ROOT4DUCKDB_JOIN_ROOT_JOIN_LOCAL_STATE_HPP
#define ROOT4DUCKDB_JOIN_ROOT_JOIN_LOCAL_STATE_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/join/root_join_task.hpp"
#include "root4duckdb/join/root_join_values.hpp"
#include "root4duckdb/reader/root_object_reader.hpp"
#include "root4duckdb/reader/root_path_reader.hpp"
#include "duckdb/function/table_function.hpp"

#include <memory>
#include <string>
#include <vector>

class TFile;

namespace duckdb::rootlake
{

class RootBasketPrefetchQueue;
class RootIoDiagnostic;

struct RootJoinLocalState final : LocalTableFunctionState
{
    RootJoinLocalState();
    ~RootJoinLocalState() override;

    std::unique_ptr<TFile> file;
    std::unique_ptr<RootBasketPrefetchQueue> basket_prefetch;
    std::unique_ptr<RootIoDiagnostic> root_io;
    RootObjectReader object_reader;
    RootPathReader left_reader;
    RootPathReader right_reader;
    std::string current_uri;
    std::string left_schema;
    std::string right_schema;
    std::string source_id;
    uint64_t event_base = 0;
    RootJoinTask task;
    idx_t next_task_in_group = 0;
    idx_t task_group_end = 0;
    uint64_t file_cache_bytes = 0;
    RootNumericBuffer page;
    std::vector<int32_t> flat_indices;
    uint64_t entry = 0;
    bool task_active = false;
    RootJoinValues left_values;
    RootJoinValues right_values;
    std::vector<idx_t> right_order;
    idx_t left_cursor = 0;
    idx_t matched_left = 0;
    idx_t match_cursor = 0;
    idx_t match_end = 0;
};

} // namespace duckdb::rootlake

#endif
