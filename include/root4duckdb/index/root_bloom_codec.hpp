#ifndef ROOT4DUCKDB_INDEX_ROOT_BLOOM_CODEC_HPP
#define ROOT4DUCKDB_INDEX_ROOT_BLOOM_CODEC_HPP

#include <cstdint>
#include <string>

namespace duckdb::rootlake::bloom_detail
{

inline constexpr char BLOOM_MAGIC[] = {'R', '4', 'B', 'F'};
inline constexpr uint8_t BLOOM_VERSION = 1;
inline constexpr uint16_t BLOOM_HEADER_SIZE = 24;

uint64_t CanonicalDoubleHash(double value);
uint64_t Mix64(uint64_t value);
void SetBloomBits(std::string& payload, uint64_t hash, uint8_t hash_count);
void AppendUInt16(std::string& out, uint16_t value);
void AppendUInt64(std::string& out, uint64_t value);
uint16_t ReadUInt16(const std::string& bytes, size_t offset);
uint64_t ReadUInt64(const std::string& bytes, size_t offset);

} // namespace duckdb::rootlake::bloom_detail

#endif
