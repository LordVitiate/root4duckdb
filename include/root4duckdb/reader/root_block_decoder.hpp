#ifndef ROOT4DUCKDB_READER_ROOT_BLOCK_DECODER_HPP
#define ROOT4DUCKDB_READER_ROOT_BLOCK_DECODER_HPP

#include <cstddef>
#include <cstdint>
#include <string>

namespace duckdb::rootlake
{

inline constexpr size_t ROOT_ZIP_HEADER_SIZE = 9;

using RootLegacyDecode = bool (*)(uint8_t*, size_t, uint8_t*, size_t, std::string&);

class RootBlockDecoder
{
  public:
    virtual ~RootBlockDecoder() = default;
    virtual bool Decode(const uint8_t* input, size_t input_size, uint8_t* output, size_t output_size,
                        std::string& failure_reason) const = 0;
};

bool DecodeRootBlock(uint8_t* input, size_t input_size, uint8_t* output, size_t output_size, bool compressed,
                     RootLegacyDecode legacy, std::string& failure_reason);

} // namespace duckdb::rootlake

#endif
