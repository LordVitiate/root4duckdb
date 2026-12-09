#ifndef ROOT4DUCKDB_READER_ROOT_PHYSICAL_BASKET_HPP
#define ROOT4DUCKDB_READER_ROOT_PHYSICAL_BASKET_HPP

#include "root4duckdb/reader/root_compressed_sections.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class TBranch;

namespace duckdb::rootlake
{

struct RootPhysicalBasketInfo
{
    int basket_number = -1;
    uint64_t physical_offset = 0;
    uint32_t key_length = 0;
    uint32_t compressed_size = 0;
    uint32_t uncompressed_size = 0;
};

class RootPhysicalBasket
{
  public:
    bool Inspect(TBranch* branch, int basket_number, std::string& reason);
    bool Load(TBranch* branch, int basket_number, uint64_t basket_entry_begin, uint64_t basket_entry_end,
              std::string& reason);
    bool EntrySlice(uint64_t local_entry, uint64_t max_entry_bytes, const uint8_t*& bytes, size_t& size,
                    std::string& reason) const;
    void Reset() noexcept;
    const RootPhysicalBasketInfo& Info() const noexcept;
    const std::vector<RootCompressedSection>& Sections() const noexcept;
    bool Loaded() const noexcept;

  private:
    RootPhysicalBasketInfo info;
    std::vector<uint8_t> payload;
    std::vector<uint32_t> offsets;
    std::vector<RootCompressedSection> sections;
    uint32_t data_end = 0;
};

} // namespace duckdb::rootlake

#endif
