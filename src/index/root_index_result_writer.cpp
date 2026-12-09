#include "root4duckdb/index/root_index_result_writer.hpp"
#include "root4duckdb/index/root_index_global_state.hpp"

namespace duckdb::rootlake
{

void RootIndexResultWriter::Write(TableFunctionInput& input, DataChunk& output) const
{
    auto& state = input.global_state->Cast<BuildIndexGlobalState>();
    idx_t count = 0;
    while (state.offset < state.statuses.size() && count < STANDARD_VECTOR_SIZE)
    {
        const auto& row = state.statuses[state.offset++];
        output.data[0].SetValue(count, Value(row.file_path));
        output.data[1].SetValue(count, Value(row.file_id));
        output.data[2].SetValue(count, Value(row.schema_id));
        output.data[3].SetValue(count, Value::UBIGINT(row.entries));
        output.data[4].SetValue(count, Value::UBIGINT(row.flattened_values));
        output.data[5].SetValue(count, Value::UBIGINT(row.baskets));
        output.data[6].SetValue(count, Value(row.status));
        output.data[7].SetValue(count, Value(row.message));
        output.data[8].SetValue(count, Value(state.snapshot_id));
        output.data[9].SetValue(count, Value(state.snapshot_dir));
        output.data[10].SetValue(count, Value::UINTEGER(state.requested_threads));
        output.data[11].SetValue(count, Value::UINTEGER(state.effective_threads));
        output.data[12].SetValue(count, Value::BOOLEAN(state.published));
        output.data[13].SetValue(count, Value(state.publish_mode));
        output.data[14].SetValue(count, Value(state.chunk_id));
        output.data[15].SetValue(count, Value(state.manifest_fingerprint));
        output.data[16].SetValue(count, Value(state.dictionary_fingerprint));
        ++count;
    }
    output.SetCardinalityUnsafe(count);
}

} // namespace duckdb::rootlake
