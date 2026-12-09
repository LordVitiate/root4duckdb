#include "root4duckdb/direct/root_scan_local_state.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"

#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"

namespace duckdb::rootlake::direct
{

RootScanLocalState::RootScanLocalState() = default;
RootScanLocalState::~RootScanLocalState() = default;
void RootScanLocalState::PrefetchEntry(RootScanGlobalState& global, uint64_t entry, uint64_t end)
{
    if (!basket_prefetch || !basket_prefetch->Enabled())
    {
        return;
    }
    const auto before_planned = basket_prefetch->PlannedBaskets();
    const auto before_baskets = basket_prefetch->PrefetchedBaskets();
    const auto before_bytes = basket_prefetch->PrefetchedBytes();
    if (!prefetch_started)
    {
        basket_prefetch->StartEntries(entry, end, prefetch_branches, selected_entries,
                                      global.entry_intervals ? &*global.entry_intervals : nullptr);
        prefetch_started = true;
    }
    basket_prefetch->AdvanceEntry(entry);
    const auto planned = basket_prefetch->PlannedBaskets() - before_planned;
    const auto hints = basket_prefetch->PrefetchedBaskets() - before_baskets;
    if (planned)
    {
        global.prefetch_planned_baskets.fetch_add(planned, std::memory_order_relaxed);
    }
    if (hints)
    {
        global.prefetch_hint_baskets.fetch_add(hints, std::memory_order_relaxed);
        global.prefetch_hint_bytes.fetch_add(basket_prefetch->PrefetchedBytes() - before_bytes,
                                             std::memory_order_relaxed);
    }
}

} // namespace duckdb::rootlake::direct
