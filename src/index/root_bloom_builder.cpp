#include "root4duckdb/index/root_bloom_builder.hpp"
#include "root4duckdb/index/root_bloom_codec.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace duckdb::rootlake
{

RootBloomBuilder::RootBloomBuilder(uint32_t max_payload_bytes_p, double false_positive_rate_p)
    : max_payload_bytes(max_payload_bytes_p), false_positive_rate(std::clamp(false_positive_rate_p, 1e-9, 0.5))
{
}

void RootBloomBuilder::Add(double value)
{
    if (max_payload_bytes == 0 || !std::isfinite(value))
    {
        return;
    }
    const auto hash = bloom_detail::CanonicalDoubleHash(value);
    if (streaming_bits.empty())
    {
        const auto hash_limit = std::max<uint64_t>(1, max_payload_bytes / sizeof(uint64_t));
        if (hashes.size() < hash_limit)
        {
            hashes.push_back(hash);
            ++value_count;
            return;
        }
        streaming_bits.assign(max_payload_bytes, '\0');
        const auto ideal_hashes = std::llround(-std::log(false_positive_rate) / std::log(2.0));
        streaming_hash_count = static_cast<uint8_t>(std::clamp<long long>(ideal_hashes, 1, 16));
        for (const auto buffered_hash : hashes)
        {
            bloom_detail::SetBloomBits(streaming_bits, buffered_hash, streaming_hash_count);
        }
        std::vector<uint64_t>().swap(hashes);
    }
    bloom_detail::SetBloomBits(streaming_bits, hash, streaming_hash_count);
    ++value_count;
}

uint64_t RootBloomBuilder::MemoryUsage() const
{
    return static_cast<uint64_t>(hashes.capacity()) * sizeof(uint64_t) +
           (streaming_bits.empty() ? 0ULL : static_cast<uint64_t>(streaming_bits.capacity()));
}

std::string RootBloomBuilder::SerializeAndRelease()
{
    if (value_count == 0)
    {
        return {};
    }
    std::string payload;
    uint8_t hash_count = streaming_hash_count;
    if (!streaming_bits.empty())
    {
        payload.swap(streaming_bits);
    }
    else
    {
        const auto count = static_cast<double>(value_count);
        const auto denominator = std::log(2.0) * std::log(2.0);
        const auto ideal_bits = static_cast<uint64_t>(std::ceil(-count * std::log(false_positive_rate) / denominator));
        const auto maximum_bits = static_cast<uint64_t>(max_payload_bytes) * 8ULL;
        const auto bit_count = std::max<uint64_t>(8, std::min<uint64_t>(ideal_bits, maximum_bits));
        const auto payload_bytes = static_cast<size_t>((bit_count + 7) / 8);
        const auto ideal_hashes =
            static_cast<uint32_t>(std::llround((static_cast<double>(payload_bytes * 8ULL) / count) * std::log(2.0)));
        hash_count = static_cast<uint8_t>(std::clamp<uint32_t>(ideal_hashes, 1, 16));
        payload.assign(payload_bytes, '\0');
        for (const auto hash : hashes)
        {
            bloom_detail::SetBloomBits(payload, hash, hash_count);
        }
    }
    std::vector<uint64_t>().swap(hashes);
    std::string out;
    out.reserve(bloom_detail::BLOOM_HEADER_SIZE + payload.size());
    out.append(bloom_detail::BLOOM_MAGIC, sizeof(bloom_detail::BLOOM_MAGIC));
    out.push_back(static_cast<char>(bloom_detail::BLOOM_VERSION));
    out.push_back(static_cast<char>(hash_count));
    bloom_detail::AppendUInt16(out, bloom_detail::BLOOM_HEADER_SIZE);
    bloom_detail::AppendUInt64(out, static_cast<uint64_t>(payload.size()) * 8ULL);
    bloom_detail::AppendUInt64(out, value_count);
    out.append(payload);
    value_count = 0;
    return out;
}

} // namespace duckdb::rootlake
