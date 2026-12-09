#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_BASKET_CACHE_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_BASKET_CACHE_HPP

#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/reader/root_compressed_sections.hpp"
#include "root4duckdb/reader/root_physical_basket.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

class TBranch;

namespace duckdb::rootlake
{

/// Physical metadata for the currently loaded basket.
struct SerializedBasketInfo
{
    int32_t basket_number = -1;
    uint64_t entry_begin = 0;
    uint64_t entry_end = 0;
    uint64_t physical_offset = 0;
    uint32_t key_length = 0;
    uint32_t compressed_size = 0;
    uint32_t uncompressed_size = 0;
    std::string section_map;
};

/// Worker-local physical basket cache shared by projections of one branch.
class SerializedBasketCache
{
  public:
    SerializedBasketCache();
    ~SerializedBasketCache() noexcept;
    SerializedBasketCache(const SerializedBasketCache&) = delete;
    SerializedBasketCache& operator=(const SerializedBasketCache&) = delete;

    void Bind(TBranch* branch_p);
    void SetPhysicalSectionMap(const std::string& section_map);
    void SetCaptureCompressionSections(bool enabled) noexcept;
    void SetLoadTiming(RootAtomicTimingStage* timing) noexcept;
    void Reset() noexcept;

    bool EntrySlice(uint64_t entry, uint64_t max_entry_bytes, const uint8_t*& begin, size_t& size,
                    bool& loaded_new_basket, uint64_t& compressed_bytes, std::string& failure_reason);
    bool CurrentBasketInfo(SerializedBasketInfo& info) const;
    bool LastSliceUsedSection() const noexcept;
    TBranch* Branch() const noexcept;
    /// Count actual basket loads (cache hits do not advance this counter).
    uint64_t LoadedBaskets() const noexcept;
    const RootDiagnosticStage& BasketLoadTiming() const noexcept;

  private:
    bool LoadBasket(uint64_t entry, bool& loaded_new_basket, uint64_t& compressed_bytes, std::string& failure_reason);

    TBranch* branch = nullptr;
    RootPhysicalBasket physical_basket;
    int current_basket = -1;
    uint64_t loaded_baskets = 0;
    RootDiagnosticStage basket_load_timing;
    RootAtomicTimingStage* load_timing = nullptr;
    uint64_t current_basket_entry_begin = 0;
    uint64_t current_basket_entry_end = 0;
    RootCompressedSectionReader section_reader;
    std::string current_section_map;
    bool capture_compression_sections = false;
    bool last_slice_used_section = false;
};

} // namespace duckdb::rootlake

#endif
