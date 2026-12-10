#include "root4duckdb/graph/graph_key_collector.hpp"
#include "duckdb/common/mutex.hpp"
#include "duckdb/main/client_context.hpp"
#include <unordered_map>
#include <limits>

namespace duckdb::rootlake::graph
{
namespace
{
struct CollectorState final : GlobalOperatorState
{
    mutex guard;
    GraphKeyRows rows;
    std::unordered_multimap<hash_t, idx_t> hashes;
    uint64_t budget = 0;
    uint64_t used = 0;
    bool disabled = false;
    bool ready = false;
};

bool CollectRow(const vector<GraphSelectionKey>& keys, DataChunk& input, idx_t row, CollectorState& state)
{
    vector<Value> tuple;
    tuple.reserve(keys.size());
    uint64_t bytes = sizeof(vector<Value>) + 128 + keys.size() * (sizeof(Value) + 32);
    hash_t hash = 0;
    for (const auto& key : keys)
    {
        auto value = input.GetValue(key.build_index, row);
        if (value.IsNull())
        {
            if (!key.null_equal)
            {
                return true;
            }
            value = Value(key.storage_type);
        }
        else if (!key.compression_offset.IsNull())
        {
            const auto base = HugeIntValue::Get(key.compression_offset.DefaultCastAs(LogicalType::HUGEINT));
            const auto delta = HugeIntValue::Get(value.DefaultCastAs(LogicalType::HUGEINT));
            auto original = Value::HUGEINT(base + delta).DefaultTryCastAs(key.storage_type, nullptr, true);
            if (!original)
            {
                return true;
            }
            value = std::move(*original);
        }
        else if (key.type != key.storage_type)
        {
            auto original = value.DefaultTryCastAs(key.storage_type, nullptr, true);
            if (!original)
            {
                return true;
            }
            auto roundtrip = original->DefaultTryCastAs(key.type, nullptr, true);
            if (!roundtrip || *roundtrip != value)
            {
                return true;
            }
            value = std::move(*original);
        }
        if (!value.IsNull() && value.type().id() == LogicalTypeId::VARCHAR)
        {
            const auto size = StringValue::Get(value).size();
            if (size > (std::numeric_limits<uint64_t>::max() - bytes) / 4)
            {
                return false;
            }
            bytes += size * 4;
        }
        hash ^= value.Hash() + static_cast<hash_t>(0x9e3779b9U) + (hash << 6U) + (hash >> 2U);
        tuple.push_back(std::move(value));
    }
    const auto matches = state.hashes.equal_range(hash);
    for (auto it = matches.first; it != matches.second; ++it)
    {
        if (state.rows[it->second] == tuple)
        {
            return true;
        }
    }
    if (bytes > state.budget - state.used)
    {
        return false;
    }
    state.used += bytes;
    state.hashes.emplace(hash, state.rows.size());
    state.rows.push_back(std::move(tuple));
    return true;
}

}

GraphKeyCollector::GraphKeyCollector(PhysicalPlan& plan, PhysicalOperator& child, vector<GraphSelectionKey> keys_p)
    : PhysicalOperator(plan, PhysicalOperatorType::EXTENSION, child.types, child.estimated_cardinality),
      keys(std::move(keys_p))
{
    children.push_back(child);
}

string GraphKeyCollector::GetName() const { return "GRAPH_KEY_COLLECTOR"; }
bool GraphKeyCollector::ParallelOperator() const { return true; }
bool GraphKeyCollector::RequiresOperatorFinalize() const { return true; }

unique_ptr<GlobalOperatorState> GraphKeyCollector::GetGlobalOperatorState(ClientContext& context) const
{
    auto state = make_uniq<CollectorState>();
    Value budget;
    if (context.TryGetCurrentSetting(Identifier("root_graph_selection_budget_bytes"), budget))
    {
        state->budget = budget.GetValue<uint64_t>();
    }
    state->disabled = state->budget == 0;
    return state;
}

OperatorResultType GraphKeyCollector::Execute(ExecutionContext&, DataChunk& input, DataChunk& output,
                                              GlobalOperatorState& state_p, OperatorState&) const
{
    auto& state = state_p.Cast<CollectorState>();
    {
        lock_guard<mutex> lock(state.guard);
        if (!state.disabled)
        {
            for (idx_t row = 0; row < input.size(); ++row)
            {
                if (!CollectRow(keys, input, row, state))
                {
                    state.disabled = true;
                    break;
                }
            }
            if (state.disabled)
            {
                GraphKeyRows empty;
                state.rows.swap(empty);
                std::unordered_multimap<hash_t, idx_t> empty_hashes;
                state.hashes.swap(empty_hashes);
            }
        }
    }
    output.Reference(input);
    return OperatorResultType::NEED_MORE_INPUT;
}

OperatorFinalResultType GraphKeyCollector::OperatorFinalize(Pipeline&, Event&, ClientContext&,
                                                            OperatorFinalizeInput& input) const
{
    auto& state = input.global_state.Cast<CollectorState>();
    lock_guard<mutex> lock(state.guard);
    std::unordered_multimap<hash_t, idx_t> empty_hashes;
    state.hashes.swap(empty_hashes);
    state.ready = true;
    return OperatorFinalResultType::FINISHED;
}

bool GraphKeyCollector::ReadKeys(GraphKeyRows& rows, bool& budget_exceeded)
{
    budget_exceeded = false;
    lock_guard<mutex> operator_lock(lock);
    if (!op_state)
    {
        return false;
    }
    auto& state = op_state->Cast<CollectorState>();
    lock_guard<mutex> state_lock(state.guard);
    budget_exceeded = state.disabled;
    if (!state.ready || state.disabled)
    {
        return false;
    }
    rows = state.rows;
    return true;
}
}
