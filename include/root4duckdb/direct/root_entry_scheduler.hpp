#ifndef ROOT4DUCKDB_DIRECT_ROOT_ENTRY_SCHEDULER_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_ENTRY_SCHEDULER_HPP

#include "duckdb/common/types/data_chunk.hpp"

#include <cstdint>
#include <mutex>

namespace duckdb::rootlake::direct
{

/// Claims non-overlapping entry batches for single-file scans.
class RootEntryScheduler
{
  public:
    struct WorkBatch
    {
        uint64_t start;
        uint64_t end;
        [[nodiscard]] bool HasWork() const;
    };

    RootEntryScheduler(uint64_t& next_row, uint64_t total_rows, std::mutex& coordination_mutex);

    static constexpr uint64_t DEFAULT_BATCH_SIZE = 65536;
    static constexpr uint64_t MIN_BATCH_SIZE = 64;

    WorkBatch ClaimWork(uint64_t preferred_batch_size = DEFAULT_BATCH_SIZE);
    [[nodiscard]] static idx_t EstimateWorkUnits(uint64_t total_rows, uint64_t batch_size = DEFAULT_BATCH_SIZE);

  private:
    uint64_t& next_row_;
    uint64_t total_rows_;
    std::mutex& mutex_;
};

} // namespace duckdb::rootlake::direct

#endif
