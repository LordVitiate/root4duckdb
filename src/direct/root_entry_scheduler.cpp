#include "root4duckdb/direct/root_entry_scheduler.hpp"

#include <algorithm>
#include <limits>

namespace duckdb::rootlake::direct
{

bool RootEntryScheduler::WorkBatch::HasWork() const
{
    return start < end;
}

RootEntryScheduler::RootEntryScheduler(uint64_t& next_row, uint64_t total_rows,
                                             std::mutex& coordination_mutex)
    : next_row_(next_row), total_rows_(total_rows), mutex_(coordination_mutex)
{
}

RootEntryScheduler::WorkBatch RootEntryScheduler::ClaimWork(uint64_t preferred_batch_size)
{
    const std::lock_guard<std::mutex> lock(mutex_);
    if (next_row_ >= total_rows_)
    {
        return {0, 0};
    }
    if (preferred_batch_size == 0)
    {
        preferred_batch_size = DEFAULT_BATCH_SIZE;
    }
    WorkBatch batch;
    batch.start = next_row_;
    const auto remaining = total_rows_ - next_row_;
    const auto count = std::min(preferred_batch_size, remaining);
    batch.end = next_row_ + count;
    next_row_ = batch.end;
    return batch;
}

idx_t RootEntryScheduler::EstimateWorkUnits(uint64_t total_rows, uint64_t batch_size)
{
    if (total_rows == 0 || batch_size == 0)
    {
        return 1;
    }
    const auto units = 1 + ((total_rows - 1) / batch_size);
    return static_cast<idx_t>(std::min<uint64_t>(units, std::numeric_limits<idx_t>::max()));
}

} // namespace duckdb::rootlake::direct
