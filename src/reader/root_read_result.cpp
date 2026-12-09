#include "root4duckdb/reader/root_primitive_memory.hpp"
#include "root4duckdb/reader/root_read_result.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace duckdb::rootlake
{

size_t ReadResult::size() const
{
    return numbers.size();
}

bool ReadResult::empty() const
{
    return numbers.empty();
}

bool ReadResult::IsString(size_t row) const
{
    return !is_string_flag.empty() && is_string_flag[row];
}

bool ReadResult::HasIndexShape(size_t depth) const
{
    return (empty() || vector_names.size() == depth) &&
           (depth == 0 ? flat_indices.empty() :
            size() <= flat_indices.max_size() / depth && flat_indices.size() == size() * depth);
}

bool ReadResult::HasIndex(size_t row, size_t axis) const
{
    return row < size() && axis < vector_names.size();
}

int32_t ReadResult::Index(size_t row, size_t axis) const
{
    return flat_indices[row * vector_names.size() + axis];
}

void ReadResult::Clear()
{
    strings.clear();
    numbers.clear();
    is_string_flag.clear();
    flat_indices.clear();
    vector_names.clear();
    source_path.clear();
    entry_id = 0;
}

void ReadResult::AppendCoordinates(int64_t entry, const std::vector<int32_t>& indices,
                                   const std::vector<std::string>& index_names)
{
    if (indices.size() != index_names.size() ||
        (!empty() && (entry != entry_id || indices.size() != vector_names.size())))
    {
        throw std::runtime_error("ROOT result has inconsistent entry or index shape");
    }
    if (empty())
    {
        entry_id = entry;
        vector_names = index_names;
    }
    flat_indices.insert(flat_indices.end(), indices.begin(), indices.end());
}

void ReadResult::AddString(const std::string& value, int64_t entry, const std::vector<int32_t>& indices,
                           const std::vector<std::string>& index_names)
{
    AppendCoordinates(entry, indices, index_names);
    if (strings.empty())
    {
        strings.resize(size());
        is_string_flag.resize(size(), false);
    }
    strings.push_back(value);
    is_string_flag.push_back(true);
    numbers.AppendPlaceholder();
}

void ReadResult::BeginNumber(int64_t entry, const std::vector<int32_t>& indices,
                             const std::vector<std::string>& index_names)
{
    AppendCoordinates(entry, indices, index_names);
    if (!is_string_flag.empty())
    {
        strings.emplace_back();
        is_string_flag.push_back(false);
    }
}

void ReadResult::AddNumber(const RootPrimitiveValue& value, int64_t entry, const std::vector<int32_t>& indices,
                           const std::vector<std::string>& index_names)
{
    BeginNumber(entry, indices, index_names);
    numbers.AppendScalar(value);
}

void ReadResult::AddPrimitive(void* pointer, MemoryPrimitiveKind kind, int64_t entry,
                              const std::vector<int32_t>& indices, const std::vector<std::string>& index_names)
{
    BeginNumber(entry, indices, index_names);
    AppendPrimitiveValue(numbers, pointer, kind);
}

void ReadResult::AddNumber(double value, int64_t entry, const std::vector<int32_t>& indices,
                           const std::vector<std::string>& index_names)
{
    AddNumber(RootPrimitiveValue::Floating(value), entry, indices, index_names);
}

void ReadResult::KeepRows(const std::vector<size_t>& positions)
{
    const auto depth = vector_names.size();
    if (!HasIndexShape(depth))
    {
        throw std::runtime_error("ROOT result has an invalid index shape");
    }
    size_t target = 0;
    for (const auto source : positions)
    {
        if (source >= size() || source < target ||
            (target != 0 && source <= positions[target - 1]))
        {
            throw std::runtime_error("ROOT selection positions must be increasing and in range");
        }
        ++target;
    }
    target = 0;
    for (const auto source : positions)
    {
        if (target != source)
        {
            numbers.MoveRow(target, source);
            if (!is_string_flag.empty())
            {
                strings[target] = std::move(strings[source]);
                is_string_flag[target] = is_string_flag[source];
            }
            if (depth != 0)
            {
                std::copy_n(flat_indices.data() + source * depth, depth, flat_indices.data() + target * depth);
            }
        }
        ++target;
    }
    numbers.resize(target);
    flat_indices.resize(target * depth);
    if (!is_string_flag.empty())
    {
        strings.resize(target);
        is_string_flag.resize(target);
    }
}

} // namespace duckdb::rootlake
