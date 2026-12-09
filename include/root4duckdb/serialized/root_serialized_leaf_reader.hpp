#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_LEAF_READER_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_LEAF_READER_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/serialized/root_serialized_plan.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class TBranch;
class TLeaf;

namespace duckdb::rootlake
{

class SerializedLeafReader final
{
  public:
    SerializedLeafReader() = default;
    ~SerializedLeafReader() noexcept;
    SerializedLeafReader(const SerializedLeafReader&) = delete;
    SerializedLeafReader& operator=(const SerializedLeafReader&) = delete;
    SerializedLeafReader(SerializedLeafReader&& other) noexcept;
    SerializedLeafReader& operator=(SerializedLeafReader&& other) noexcept;

    void Bind(TBranch* branch_p);
    void ReleaseBindings() noexcept;
    void Reset() noexcept;
    bool Decode(const uint8_t* bytes, size_t entry_size, const SerializedReadPlan& plan,
                const SerializedEntryLayout& layout, uint64_t max_values_per_entry,
                RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                std::string& failure_reason, bool collect_indices, const SelectionSpanSet* selection,
                SerializedReadCounters& counters);

  private:
    bool EnsureScratch(uint64_t value_count, const SerializedReadPlan& plan, uint64_t max_values_per_entry,
                       std::string& failure_reason);

    TBranch* branch = nullptr;
    TLeaf* leaf = nullptr;
    std::vector<std::max_align_t> leaf_scratch;
    uint64_t leaf_scratch_capacity = 0;
    bool leaf_make_class = false;
};

} // namespace duckdb::rootlake

#endif
