#include "root4duckdb/reader/root_offset_cursor.hpp"
#include "root4duckdb/reader/root_offset_traversal.hpp"
#include "duckdb/common/exception.hpp"

namespace duckdb::rootlake
{

void OffsetValueCursor::Open(void* root_object, const std::vector<PathLevel>& levels, int64_t entry_id)
{
    Reset();
    root_object_ = root_object;
    levels_ = &levels;
    entry_id_ = entry_id;
    complete_ = !root_object || levels.empty();
}

bool OffsetValueCursor::ReadPage(idx_t maximum_rows, ReadResult& result)
{
    result.Clear();
    if (maximum_rows == 0)
    {
        throw InvalidInputException("ROOT cursor page size must be positive");
    }
    if (complete_)
    {
        return false;
    }
    const auto page = offset_detail::ReadCursorPage(root_object_, *levels_, entry_id_, maximum_rows,
                                                    resume_indices_, previous_emitted_, result);
    if (result.empty())
    {
        complete_ = true;
        return false;
    }
    resume_indices_ = page.last_indices;
    previous_emitted_ = true;
    if (!page.full)
    {
        complete_ = true;
    }
    return true;
}

bool OffsetValueCursor::HasMore() const noexcept
{
    return !complete_;
}

void OffsetValueCursor::Reset() noexcept
{
    root_object_ = nullptr;
    levels_ = nullptr;
    resume_indices_.clear();
    entry_id_ = 0;
    previous_emitted_ = false;
    complete_ = true;
}

} // namespace duckdb::rootlake
