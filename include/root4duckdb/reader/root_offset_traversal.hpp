#ifndef ROOT4DUCKDB_READER_ROOT_OFFSET_TRAVERSAL_HPP
#define ROOT4DUCKDB_READER_ROOT_OFFSET_TRAVERSAL_HPP

#include "root4duckdb/reader/root_offset_types.hpp"

namespace duckdb::rootlake::offset_detail
{

struct CursorPageResult
{
    std::vector<int32_t> last_indices;
    bool full = false;
};

CursorPageResult ReadCursorPage(void* root_object, const std::vector<PathLevel>& levels, int64_t entry_id,
                                idx_t maximum_rows, const std::vector<int32_t>& resume_indices,
                                bool previous_emitted, ReadResult& result);

} // namespace duckdb::rootlake::offset_detail

#endif
