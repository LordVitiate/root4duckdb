#ifndef ROOT4DUCKDB_READER_ROOT_READ_RESULT_HPP
#define ROOT4DUCKDB_READER_ROOT_READ_RESULT_HPP

#include "root4duckdb/reader/root_primitive_memory.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

/// Flattened values and indices produced by direct semantic reads.
struct ReadResult
{
    std::vector<std::string> strings;
    RootNumericBuffer numbers;
    std::vector<bool> is_string_flag;
    std::vector<int32_t> flat_indices;
    int64_t entry_id = 0;
    std::vector<std::string> vector_names;
    std::string source_path;

    size_t size() const;
    bool empty() const;
    bool IsString(size_t row) const;
    bool HasIndex(size_t row, size_t axis) const;
    int32_t Index(size_t row, size_t axis) const;
    bool HasIndexShape(size_t depth) const;
    void KeepRows(const std::vector<size_t>& positions);
    void Clear();
    void AddString(const std::string& value, int64_t entry_id, const std::vector<int32_t>& indices,
                   const std::vector<std::string>& index_names);
    void AddNumber(const RootPrimitiveValue& value, int64_t entry_id, const std::vector<int32_t>& indices,
                   const std::vector<std::string>& index_names);
    void AddPrimitive(void* pointer, MemoryPrimitiveKind kind, int64_t entry_id,
                      const std::vector<int32_t>& indices, const std::vector<std::string>& index_names);
    void AddNumber(double value, int64_t entry_id, const std::vector<int32_t>& indices,
                   const std::vector<std::string>& index_names);

  private:
    void BeginNumber(int64_t entry, const std::vector<int32_t>& indices,
                     const std::vector<std::string>& index_names);
    void AppendCoordinates(int64_t entry, const std::vector<int32_t>& indices,
                           const std::vector<std::string>& index_names);
};

} // namespace duckdb::rootlake

#endif
