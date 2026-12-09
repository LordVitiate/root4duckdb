#include "root4duckdb/index/root_bloom_codec.hpp"

#include <cstring>

namespace duckdb::rootlake::bloom_detail
{

uint64_t CanonicalDoubleHash(double value)
{
    if (value == 0.0)
    {
        value = 0.0;
    }
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    bits ^= bits >> 33U;
    bits *= 0xFF51AFD7ED558CCDULL;
    bits ^= bits >> 33U;
    bits *= 0xC4CEB9FE1A85EC53ULL;
    bits ^= bits >> 33U;
    return bits;
}

uint64_t Mix64(uint64_t value)
{
    value ^= value >> 30;
    value *= 0xBF58476D1CE4E5B9ULL;
    value ^= value >> 27;
    value *= 0x94D049BB133111EBULL;
    value ^= value >> 31;
    return value;
}

void SetBloomBits(std::string& payload, uint64_t hash, uint8_t hash_count)
{
    const auto bit_count = static_cast<uint64_t>(payload.size()) * 8ULL;
    const auto second_hash = Mix64(hash ^ 0x9E3779B97F4A7C15ULL) | 1ULL;
    for (uint8_t i = 0; i < hash_count; ++i)
    {
        const auto bit = (hash + static_cast<uint64_t>(i) * second_hash) % bit_count;
        auto& byte = payload[static_cast<size_t>(bit / 8)];
        byte = static_cast<char>(static_cast<uint8_t>(byte) | static_cast<uint8_t>(1U << (bit % 8)));
    }
}

void AppendUInt16(std::string& out, uint16_t value)
{
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void AppendUInt64(std::string& out, uint64_t value)
{
    for (size_t i = 0; i < 8; ++i)
    {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

uint16_t ReadUInt16(const std::string& bytes, size_t offset)
{
    return static_cast<uint16_t>(static_cast<uint8_t>(bytes[offset])) |
           static_cast<uint16_t>(static_cast<uint8_t>(bytes[offset + 1])) << 8;
}

uint64_t ReadUInt64(const std::string& bytes, size_t offset)
{
    uint64_t value = 0;
    for (size_t i = 0; i < 8; ++i)
    {
        value |= static_cast<uint64_t>(static_cast<uint8_t>(bytes[offset + i])) << (8 * i);
    }
    return value;
}

} // namespace duckdb::rootlake::bloom_detail
