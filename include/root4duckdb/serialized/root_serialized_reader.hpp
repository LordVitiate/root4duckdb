#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_READER_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_READER_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/serialized/root_serialized_basket_cache.hpp"
#include "root4duckdb/serialized/root_serialized_leaf_reader.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

/// Owns one serialized basket decode state.
class SerializedBasketReader
{
  public:
    /// @name Ownership
    /// @{
    SerializedBasketReader();
    ~SerializedBasketReader() noexcept;
    SerializedBasketReader(const SerializedBasketReader&) = delete;
    SerializedBasketReader& operator=(const SerializedBasketReader&) = delete;
    SerializedBasketReader(SerializedBasketReader&&) noexcept;
    SerializedBasketReader& operator=(SerializedBasketReader&&) noexcept;
    /// @}

    /// @name Decode lifecycle
    /// @{
    void Bind(TBranch* branch_p, SerializedReadPlan plan_p, uint64_t max_entry_bytes_p = 64ULL * 1024ULL * 1024ULL,
              uint64_t max_values_per_entry_p = 10ULL * 1024ULL * 1024ULL,
              std::shared_ptr<SerializedBasketCache> shared_basket_cache_p = {});
    /// Detaches branch-local ROOT addresses without discarding metrics/plan state.
    void ReleaseBindings() noexcept;
    void SetPhysicalSectionMap(const std::string& section_map);
    void SetCaptureCompressionSections(bool enabled) noexcept;
    void Reset() noexcept;

    bool Decode(uint64_t entry, RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                std::string& failure_reason, bool collect_indices = true,
                const SelectionSpanSet* selection = nullptr);
    /// @}

    /// Serialize fixed members in bounded chunks without materializing the entry.
    bool BeginPagedEntry(uint64_t entry, std::string& reason, const SelectionSpanSet* selection = nullptr);
    bool ReadPage(size_t rows, RootNumericBuffer& values, std::vector<int32_t>& indices,
                  std::string& reason, bool collect_indices = true);
    [[nodiscard]] bool HasPage() const noexcept;
    void EndPagedEntry() noexcept;

    /// @name Reader state
    /// @{
    bool IsBound() const;
    const SerializedReadPlan& Plan() const;
    const SerializedReadCounters& Counters() const;
    bool CurrentBasketInfo(SerializedBasketInfo& info) const;
    /// @}

  private:
    bool EntrySlice(uint64_t entry, const uint8_t*& begin, size_t& size, std::string& failure_reason);
    bool DecodeNestedProjectionEntry(const uint8_t* bytes, size_t entry_size, RootNumericBuffer& values,
                                     std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                     bool collect_indices, const SelectionSpanSet* selection);
    bool DecodeRootProjectionEntry(const uint8_t* bytes, size_t entry_size, RootNumericBuffer& values,
                                   std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                   bool collect_indices, const SelectionSpanSet* selection);
    bool PrepareFixedProjectionEntry(const uint8_t* bytes, size_t entry_size, size_t& payload_offset, uint64_t& count,
                                     std::string& reason);
    bool DecodeFixedProjectionEntry(const uint8_t* bytes, size_t entry_size, RootNumericBuffer& values,
                                    std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                    bool collect_indices, const SelectionSpanSet* selection);
    TBranch* branch = nullptr;
    SerializedReadPlan plan;
    SerializedEntryLayout layout;
    SerializedVectorPageCursor page_cursor;
    uint64_t max_entry_bytes = 0;
    uint64_t max_values_per_entry = 0;
    // Standalone outer collection used while consuming member prefixes and
    // selected subtrees. It never points into a reconstructed root object.
    void* outer_collection_scratch = nullptr;
    bool owns_outer_collection_scratch = false;
    SerializedLeafReader leaf_reader;
    std::shared_ptr<SerializedBasketCache> shared_basket_cache;
    bool capture_compression_sections = false;
    int32_t resolved_element_version = -1;
    std::vector<int> resolved_prefix_element_ids;
    SerializedNestedFixedLayoutCache nested_fixed_layout_cache;
    std::unique_ptr<TStreamerInfoActions::TActionSequence> cached_action_sequence;
    uint32_t observed_memberwise_header = 0;
    SerializedReadCounters counters;
};

} // namespace duckdb::rootlake

#endif
