#ifndef ROOT4DUCKDB_READER_ROOT_COMPRESSED_SECTIONS_HPP
#define ROOT4DUCKDB_READER_ROOT_COMPRESSED_SECTIONS_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class TBranch;
class TBasket;
class TFile;

namespace duckdb::rootlake
{

bool ReadRootPhysicalBytes(TFile* file, uint64_t offset, uint64_t size, uint8_t* output, std::string& reason);
bool DecodeRootOtherCodec(uint8_t* input, size_t input_size, uint8_t* output, size_t output_size,
                          std::string& reason);

struct RootCompressedSection
{
    uint64_t compressed_offset = 0;
    uint64_t compressed_size = 0;
    uint64_t uncompressed_begin = 0;
    uint64_t uncompressed_end = 0;
    uint64_t entry_begin = 0;
    uint64_t entry_end = 0;
    uint64_t first_entry_offset = 0;
    uint64_t basket_data_end = 0;
    std::vector<uint32_t> entry_offsets;
    bool compressed = true;
};

enum class RootSectionReadResult : uint8_t
{
    NOT_APPLICABLE = 0,
    SUCCESS = 1,
    FALLBACK = 2
};

bool BuildRootCompressedSectionMap(TBranch* branch, TBasket* basket, uint64_t basket_entry_begin,
                                   std::vector<RootCompressedSection>& sections, std::string& failure_reason);
std::string SerializeRootCompressedSectionMap(const std::vector<RootCompressedSection>& sections);
bool DeserializeRootCompressedSectionMap(const std::string& blob, std::vector<RootCompressedSection>& sections);

class RootCompressedSectionReader
{
  public:
    void Bind(TBranch* branch_p) noexcept;
    void SetMap(const std::string& blob);
    [[nodiscard]] bool HasMap() const noexcept;
    void Reset() noexcept;
    RootSectionReadResult EntrySlice(uint64_t entry, uint64_t max_entry_bytes, const uint8_t*& begin, size_t& size,
                                     bool& loaded_new_data, uint64_t& compressed_bytes,
                                     std::string& failure_reason);

  private:
    bool LoadSection(size_t index, uint64_t max_entry_bytes, uint64_t& compressed_bytes, std::string& failure_reason);
    bool EnsureUncompressed(uint64_t end_offset, uint64_t max_entry_bytes, uint64_t& compressed_bytes,
                            std::string& failure_reason);

    TBranch* branch = nullptr;
    std::string map_blob;
    std::vector<RootCompressedSection> sections;
    std::vector<uint8_t> buffer;
    size_t first_section = 0;
    size_t next_section = 0;
    uint64_t buffer_begin = 0;
    bool active = false;
};

} // namespace duckdb::rootlake

#endif
