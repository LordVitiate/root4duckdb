#include "root4duckdb/index/root_bloom_filter.hpp"
#include "root4duckdb/index/root_bloom_codec.hpp"

#include <cmath>
#include <cstring>

namespace duckdb::rootlake
{

bool RootBloomFilter::MayContain(const std::string& bytes, double value)
{
    if (bytes.empty() || !std::isfinite(value))
    {
        return true;
    }
    if (bytes.size() < bloom_detail::BLOOM_HEADER_SIZE ||
        std::memcmp(bytes.data(), bloom_detail::BLOOM_MAGIC, sizeof(bloom_detail::BLOOM_MAGIC)) != 0 ||
        static_cast<uint8_t>(bytes[4]) != bloom_detail::BLOOM_VERSION)
    {
        return true;
    }
    const auto hash_count = static_cast<uint8_t>(bytes[5]);
    const auto header_size = bloom_detail::ReadUInt16(bytes, 6);
    const auto bit_count = bloom_detail::ReadUInt64(bytes, 8);
    if (hash_count == 0 || hash_count > 16 || header_size < bloom_detail::BLOOM_HEADER_SIZE ||
        header_size > bytes.size() || bit_count == 0 ||
        bit_count > static_cast<uint64_t>(bytes.size() - header_size) * 8ULL)
    {
        return true;
    }
    const auto h1 = bloom_detail::CanonicalDoubleHash(value);
    const auto h2 = bloom_detail::Mix64(h1 ^ 0x9E3779B97F4A7C15ULL) | 1ULL;
    for (uint8_t i = 0; i < hash_count; ++i)
    {
        const auto bit = (h1 + static_cast<uint64_t>(i) * h2) % bit_count;
        const auto byte = static_cast<uint8_t>(bytes[header_size + bit / 8]);
        if ((byte & static_cast<uint8_t>(1U << (bit % 8))) == 0)
        {
            return false;
        }
    }
    return true;
}

} // namespace duckdb::rootlake
