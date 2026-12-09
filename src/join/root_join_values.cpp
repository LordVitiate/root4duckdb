#include "root4duckdb/join/root_join_values.hpp"

namespace duckdb::rootlake
{

void RootJoinValues::Append(RootNumericBuffer& page, std::vector<int32_t>& flat, idx_t depth)
{
    if ((depth != 0 && page.size() > flat.max_size() / depth) || flat.size() != page.size() * depth ||
        page.size() > values.max_size() - values.size() || flat.size() > indices.max_size() - indices.size())
    {
        throw IOException("ROOT structural join decoded values have an invalid shape");
    }
    if (values.empty())
    {
        values.swap(page);
        indices.swap(flat);
        return;
    }
    values.AppendBuffer(page);
    indices.insert(indices.end(), flat.begin(), flat.end());
}

} // namespace duckdb::rootlake
