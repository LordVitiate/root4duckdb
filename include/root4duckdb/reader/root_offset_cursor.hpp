#ifndef ROOT4DUCKDB_READER_ROOT_OFFSET_CURSOR_HPP
#define ROOT4DUCKDB_READER_ROOT_OFFSET_CURSOR_HPP

#include "root4duckdb/reader/root_offset_types.hpp"

namespace duckdb::rootlake
{

/// Resumable bounded traversal of one materialized ROOT entry.
/// The caller owns the object and resolved levels; neither may change until Reset().
/// All cursor state is worker-local (CERT EXP54-CPP, CTR50-CPP, CON52-CPP).
class OffsetValueCursor final
{
  public:
    void Open(void* root_object, const std::vector<PathLevel>& levels, int64_t entry_id);
    /// Returns true when the page contains rows. Empty means traversal exhausted.
    bool ReadPage(idx_t maximum_rows, ReadResult& result);
    [[nodiscard]] bool HasMore() const noexcept;
    void Reset() noexcept;

  private:
    void* root_object_ = nullptr; // Non-owning; parent ROOT reader outlives the cursor.
    const std::vector<PathLevel>* levels_ = nullptr;
    std::vector<int32_t> resume_indices_;
    int64_t entry_id_ = 0;
    bool previous_emitted_ = false;
    bool complete_ = true;
};

} // namespace duckdb::rootlake

#endif
