#include "root4duckdb/serialized/root_serialized_basket_cache.hpp"

#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/serialized/root_serialized_basket_utils.hpp"

#include <limits>
#include <stdexcept>

namespace duckdb::rootlake
{

SerializedBasketCache::SerializedBasketCache() = default;
SerializedBasketCache::~SerializedBasketCache() noexcept = default;

void SerializedBasketCache::Bind(TBranch* branch_p)
{
    if (!branch_p)
    {
        throw std::invalid_argument("serialized basket cache requires a physical ROOT branch");
    }
    if (branch && branch != branch_p)
    {
        throw std::invalid_argument("serialized basket cache cannot be rebound to another ROOT branch");
    }
    branch = branch_p;
    section_reader.Bind(branch);
}

void SerializedBasketCache::SetPhysicalSectionMap(const std::string& section_map)
{
    section_reader.SetMap(section_map);
    current_section_map = section_map;
}

void SerializedBasketCache::SetCaptureCompressionSections(bool enabled) noexcept
{
    capture_compression_sections = enabled;
}

void SerializedBasketCache::SetLoadTiming(RootAtomicTimingStage* timing) noexcept
{
    load_timing = timing;
}

void SerializedBasketCache::Reset() noexcept
{
    branch = nullptr;
    physical_basket.Reset();
    current_basket = -1;
    loaded_baskets = 0;
    basket_load_timing = {};
    current_basket_entry_begin = 0;
    current_basket_entry_end = 0;
    section_reader.Reset();
    current_section_map.clear();
    capture_compression_sections = false;
    last_slice_used_section = false;
    load_timing = nullptr;
}

bool SerializedBasketCache::EntrySlice(uint64_t entry, uint64_t max_entry_bytes, const uint8_t*& begin, size_t& size,
                                       bool& loaded_new_basket, uint64_t& compressed_bytes, std::string& failure_reason)
{
    begin = nullptr;
    size = 0;
    last_slice_used_section = false;
    if (!section_reader.HasMap())
    {
        if (!LoadBasket(entry, loaded_new_basket, compressed_bytes, failure_reason))
        {
            return false;
        }
        return physical_basket.EntrySlice(entry - current_basket_entry_begin, max_entry_bytes, begin, size,
                                          failure_reason);
    }
    bool loaded_section = false;
    uint64_t section_bytes = 0;
    std::string section_reason;
    const auto section_result =
        section_reader.EntrySlice(entry, max_entry_bytes, begin, size, loaded_section, section_bytes, section_reason);
    if (section_result == RootSectionReadResult::SUCCESS)
    {
        SerializedBasketRange range;
        if (!ResolveSerializedBasket(branch, entry, range, failure_reason))
        {
            return false;
        }
        if (range.number != current_basket)
        {
            if (!physical_basket.Inspect(branch, range.number, failure_reason))
            {
                return false;
            }
            current_basket = range.number;
            current_basket_entry_begin = range.entry_begin;
            current_basket_entry_end = range.entry_end;
        }
        last_slice_used_section = true;
        loaded_new_basket = loaded_section;
        compressed_bytes = section_bytes;
        return true;
    }
    if (section_result == RootSectionReadResult::FALLBACK)
    {
        failure_reason = section_reason.empty() ? "ROOT section map does not cover requested entry" : section_reason;
        return false;
    }
    bool loaded_basket = false;
    uint64_t basket_bytes = 0;
    if (!LoadBasket(entry, loaded_basket, basket_bytes, failure_reason))
    {
        return false;
    }
    loaded_new_basket = loaded_section || loaded_basket;
    compressed_bytes = section_bytes > std::numeric_limits<uint64_t>::max() - basket_bytes
                           ? std::numeric_limits<uint64_t>::max()
                           : section_bytes + basket_bytes;
    return physical_basket.EntrySlice(entry - current_basket_entry_begin, max_entry_bytes, begin, size, failure_reason);
}

bool SerializedBasketCache::CurrentBasketInfo(SerializedBasketInfo& info) const
{
    if (!branch || current_basket < 0)
    {
        return false;
    }
    info.basket_number = current_basket;
    info.entry_begin = current_basket_entry_begin;
    info.entry_end = current_basket_entry_end;
    info.physical_offset = physical_basket.Info().physical_offset;
    info.key_length = physical_basket.Info().key_length;
    info.compressed_size = physical_basket.Info().compressed_size;
    info.uncompressed_size = physical_basket.Info().uncompressed_size;
    info.section_map = current_section_map;
    return true;
}

bool SerializedBasketCache::LastSliceUsedSection() const noexcept
{
    return last_slice_used_section;
}

TBranch* SerializedBasketCache::Branch() const noexcept
{
    return branch;
}

uint64_t SerializedBasketCache::LoadedBaskets() const noexcept
{
    return loaded_baskets;
}

const RootDiagnosticStage& SerializedBasketCache::BasketLoadTiming() const noexcept
{
    return basket_load_timing;
}

bool SerializedBasketCache::LoadBasket(uint64_t entry, bool& loaded_new_basket, uint64_t& compressed_bytes,
                                       std::string& failure_reason)
{
    loaded_new_basket = false;
    compressed_bytes = 0;
    if (!branch)
    {
        failure_reason = "serialized basket cache is not bound";
        return false;
    }
    if (physical_basket.Loaded() && current_basket >= 0 &&
        entry >= current_basket_entry_begin && entry < current_basket_entry_end)
    {
        return true;
    }
    SerializedBasketRange range;
    if (!ResolveSerializedBasket(branch, entry, range, failure_reason))
    {
        return false;
    }
    const auto basket_number = range.number;
    const auto basket_begin = range.entry_begin;
    const auto basket_end = range.entry_end;
    if (basket_number == current_basket && physical_basket.Loaded())
    {
        return true;
    }
    physical_basket.Reset();
    current_section_map.clear();
    auto load = [&]() {
        RootDiagnosticScope timing(RootDiagnosticEnabled("ROOT4DUCKDB_INDEX_DETAIL_TIMING")
                                       ? &basket_load_timing : nullptr);
        RootAtomicTimingScope reader_timing(load_timing);
        return physical_basket.Load(branch, basket_number, basket_begin, basket_end, failure_reason);
    };
    if (!load())
    {
        return false;
    }
    current_basket = basket_number;
    current_basket_entry_begin = basket_begin;
    current_basket_entry_end = basket_end;
    if (capture_compression_sections && physical_basket.Sections().size() > 1)
    {
        current_section_map = SerializeRootCompressedSectionMap(physical_basket.Sections());
    }
    loaded_new_basket = true;
    ++loaded_baskets;
    compressed_bytes = physical_basket.Info().compressed_size;
    return true;
}

} // namespace duckdb::rootlake
