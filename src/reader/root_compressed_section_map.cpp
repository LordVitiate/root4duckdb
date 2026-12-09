#include "root4duckdb/reader/root_compressed_sections.hpp"

#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/reader/root_block_decoder.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace duckdb::rootlake
{

namespace
{

constexpr char SECTION_MAGIC[] = {'R', '4', 'S', 'C'};
constexpr uint8_t SECTION_VERSION = 2;
constexpr uint8_t SECTION_VERSION_LEGACY = 1;
constexpr size_t SECTION_HEADER_BYTES = 12;
constexpr size_t SECTION_RECORD_BYTES_V1 = 64;
constexpr size_t SECTION_RECORD_BYTES_V2 = 76;

void AppendU32(std::string& out, uint32_t value)
{
    for (unsigned shift = 0; shift < 32; shift += 8)
    {
        out.push_back(static_cast<char>((value >> shift) & 0xFFU));
    }
}

void AppendU64(std::string& out, uint64_t value)
{
    for (unsigned shift = 0; shift < 64; shift += 8)
    {
        out.push_back(static_cast<char>((value >> shift) & 0xFFU));
    }
}

bool ReadU32(const std::string& input, size_t& offset, uint32_t& value)
{
    if (offset > input.size() || input.size() - offset < sizeof(uint32_t))
    {
        return false;
    }
    value = 0;
    for (unsigned shift = 0; shift < 32; shift += 8)
    {
        value |= static_cast<uint32_t>(static_cast<uint8_t>(input[offset++])) << shift;
    }
    return true;
}

bool ReadU64(const std::string& input, size_t& offset, uint64_t& value)
{
    if (offset > input.size() || input.size() - offset < sizeof(uint64_t))
    {
        return false;
    }
    value = 0;
    for (unsigned shift = 0; shift < 64; shift += 8)
    {
        value |= static_cast<uint64_t>(static_cast<uint8_t>(input[offset++])) << shift;
    }
    return true;
}

bool FillEntryRanges(TBasket* basket, uint64_t basket_entry_begin, std::vector<RootCompressedSection>& sections,
                     std::string& failure_reason)
{
    if (basket && basket->GetDisplacement())
    {
        failure_reason = "ROOT basket displacement is not supported by section indexing";
        return false;
    }
    auto* offsets = basket ? basket->GetEntryOffset() : nullptr;
    const int entries = basket ? basket->GetNevBuf() : 0;
    const int key_length = basket ? basket->GetKeylen() : 0;
    if (!offsets || entries <= 0 || key_length < 0)
    {
        failure_reason = "ROOT basket has no usable entry-offset table for section indexing";
        return false;
    }
    std::vector<uint64_t> starts;
    starts.reserve(static_cast<size_t>(entries));
    for (int i = 0; i < entries; ++i)
    {
        if (offsets[i] < key_length)
        {
            failure_reason = "ROOT basket entry offset precedes its key";
            return false;
        }
        starts.push_back(static_cast<uint64_t>(offsets[i] - key_length));
    }
    size_t local = 0;
    for (auto& section : sections)
    {
        while (local < starts.size() && starts[local] < section.uncompressed_begin)
        {
            ++local;
        }
        const auto first = local;
        while (local < starts.size() && starts[local] < section.uncompressed_end)
        {
            ++local;
        }
        if (first > std::numeric_limits<uint64_t>::max() - basket_entry_begin ||
            local > std::numeric_limits<uint64_t>::max() - basket_entry_begin)
        {
            failure_reason = "ROOT section entry range exceeds UINT64";
            return false;
        }
        section.entry_begin = basket_entry_begin + static_cast<uint64_t>(first);
        section.entry_end = basket_entry_begin + static_cast<uint64_t>(local);
        section.first_entry_offset = first < starts.size() ? starts[first] : section.uncompressed_end;
        section.entry_offsets.clear();
        section.entry_offsets.reserve(local - first);
        for (size_t index = first; index < local; ++index)
        {
            if (starts[index] > std::numeric_limits<uint32_t>::max())
            {
                failure_reason = "ROOT section entry offset exceeds UINT32";
                return false;
            }
            section.entry_offsets.push_back(static_cast<uint32_t>(starts[index]));
        }
    }
    return true;
}

} // namespace

bool BuildRootCompressedSectionMap(TBranch* branch, TBasket* basket, uint64_t basket_entry_begin,
                                   std::vector<RootCompressedSection>& sections, std::string& failure_reason)
{
    sections.clear();
    if (!branch || !basket)
    {
        failure_reason = "ROOT section map requires a branch and loaded basket";
        return false;
    }
    auto* tree = branch->GetTree();
    auto* file = tree ? tree->GetCurrentFile() : nullptr;
    const int key_length = basket->GetKeylen();
    const int nbytes = basket->GetNbytes();
    const int object_length = basket->GetObjlen();
    const int last = basket->GetLast();
    const Long64_t seek = basket->GetSeekKey();
    if (!file || key_length < 0 || nbytes <= key_length || object_length <= 0 || last < key_length ||
        last - key_length > object_length || seek < 0)
    {
        failure_reason = "ROOT basket has invalid physical bounds for section indexing";
        return false;
    }
    const uint64_t basket_data_end = static_cast<uint64_t>(last - key_length);
    const uint64_t compressed_payload = static_cast<uint64_t>(nbytes - key_length);
    const uint64_t uncompressed_payload = static_cast<uint64_t>(object_length);
    const uint64_t payload_offset = static_cast<uint64_t>(seek) + static_cast<uint64_t>(key_length);
    if (payload_offset < static_cast<uint64_t>(seek))
    {
        failure_reason = "ROOT basket payload offset overflow";
        return false;
    }

    if (compressed_payload == uncompressed_payload)
    {
        sections.emplace_back();
        auto& section = sections.back();
        section.compressed_offset = payload_offset;
        section.compressed_size = compressed_payload;
        section.uncompressed_end = uncompressed_payload;
        section.compressed = false;
    }
    else
    {
        uint64_t compressed_cursor = 0;
        uint64_t uncompressed_cursor = 0;
        while (compressed_cursor < compressed_payload)
        {
            if (compressed_payload - compressed_cursor < static_cast<uint64_t>(ROOT_ZIP_HEADER_SIZE))
            {
                failure_reason = "ROOT compression section has a truncated header";
                sections.clear();
                return false;
            }
            uint8_t header[ROOT_ZIP_HEADER_SIZE] = {};
            const uint64_t header_offset = payload_offset + compressed_cursor;
            if (header_offset < payload_offset ||
                !ReadRootPhysicalBytes(file, header_offset, ROOT_ZIP_HEADER_SIZE, header, failure_reason))
            {
                sections.clear();
                return false;
            }
            int source_size = 0;
            int target_size = 0;
            if (R__unzip_header(&source_size, header, &target_size) != 0 ||
                source_size <= static_cast<int>(ROOT_ZIP_HEADER_SIZE) || target_size <= 0)
            {
                failure_reason = "ROOT compression section header is invalid";
                sections.clear();
                return false;
            }
            const uint64_t source = static_cast<uint64_t>(source_size);
            const uint64_t target = static_cast<uint64_t>(target_size);
            if (source > compressed_payload - compressed_cursor ||
                target > uncompressed_payload - uncompressed_cursor)
            {
                failure_reason = "ROOT compression section exceeds basket bounds";
                sections.clear();
                return false;
            }
            sections.emplace_back();
            auto& section = sections.back();
            section.compressed_offset = header_offset;
            section.compressed_size = source;
            section.uncompressed_begin = uncompressed_cursor;
            section.uncompressed_end = uncompressed_cursor + target;
            compressed_cursor += source;
            uncompressed_cursor += target;
        }
        if (compressed_cursor != compressed_payload || uncompressed_cursor != uncompressed_payload)
        {
            failure_reason = "ROOT compression sections do not cover the basket payload exactly";
            sections.clear();
            return false;
        }
    }
    if (!FillEntryRanges(basket, basket_entry_begin, sections, failure_reason))
    {
        sections.clear();
        return false;
    }
    for (auto& section : sections)
    {
        section.basket_data_end = basket_data_end;
    }
    return true;
}

std::string SerializeRootCompressedSectionMap(const std::vector<RootCompressedSection>& sections)
{
    if (sections.empty() || sections.size() > std::numeric_limits<uint32_t>::max())
    {
        return {};
    }
    size_t total_size = SECTION_HEADER_BYTES;
    for (const auto& section : sections)
    {
        if (section.entry_offsets.size() > std::numeric_limits<uint32_t>::max() ||
            section.entry_offsets.size() >
                (std::numeric_limits<size_t>::max() - SECTION_RECORD_BYTES_V2) / sizeof(uint32_t))
        {
            return {};
        }
        const size_t record_size =
            SECTION_RECORD_BYTES_V2 + section.entry_offsets.size() * sizeof(uint32_t);
        if (total_size > std::numeric_limits<size_t>::max() - record_size)
        {
            return {};
        }
        total_size += record_size;
    }
    std::string result;
    result.reserve(total_size);
    result.append(SECTION_MAGIC, sizeof(SECTION_MAGIC));
    result.push_back(static_cast<char>(SECTION_VERSION));
    result.append(3, '\0');
    AppendU32(result, static_cast<uint32_t>(sections.size()));
    for (const auto& section : sections)
    {
        AppendU64(result, section.compressed_offset);
        AppendU64(result, section.compressed_size);
        AppendU64(result, section.uncompressed_begin);
        AppendU64(result, section.uncompressed_end);
        AppendU64(result, section.entry_begin);
        AppendU64(result, section.entry_end);
        AppendU64(result, section.first_entry_offset);
        AppendU64(result, section.basket_data_end);
        AppendU64(result, section.compressed ? 1 : 0);
        AppendU32(result, static_cast<uint32_t>(section.entry_offsets.size()));
        for (const auto entry_offset : section.entry_offsets)
        {
            AppendU32(result, entry_offset);
        }
    }
    return result;
}

bool DeserializeRootCompressedSectionMap(const std::string& blob, std::vector<RootCompressedSection>& sections)
{
    sections.clear();
    if (blob.size() < SECTION_HEADER_BYTES ||
        !std::equal(SECTION_MAGIC, SECTION_MAGIC + sizeof(SECTION_MAGIC), blob.begin()) ||
        (static_cast<uint8_t>(blob[4]) != SECTION_VERSION &&
         static_cast<uint8_t>(blob[4]) != SECTION_VERSION_LEGACY) ||
        blob[5] != 0 || blob[6] != 0 || blob[7] != 0)
    {
        return false;
    }
    const auto version = static_cast<uint8_t>(blob[4]);
    size_t offset = 8;
    uint32_t count = 0;
    if (!ReadU32(blob, offset, count))
    {
        return false;
    }
    if (version == SECTION_VERSION_LEGACY &&
        (static_cast<size_t>(count) >
             (std::numeric_limits<size_t>::max() - SECTION_HEADER_BYTES) / SECTION_RECORD_BYTES_V1 ||
         blob.size() != SECTION_HEADER_BYTES + static_cast<size_t>(count) * SECTION_RECORD_BYTES_V1))
    {
        return false;
    }
    sections.reserve(count);
    uint64_t previous_compressed_end = 0;
    uint64_t previous_uncompressed_end = 0;
    uint64_t basket_data_end = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        RootCompressedSection section;
        uint64_t compressed_flag = 0;
        if (!ReadU64(blob, offset, section.compressed_offset) || !ReadU64(blob, offset, section.compressed_size) ||
            !ReadU64(blob, offset, section.uncompressed_begin) || !ReadU64(blob, offset, section.uncompressed_end) ||
            !ReadU64(blob, offset, section.entry_begin) || !ReadU64(blob, offset, section.entry_end) ||
            !ReadU64(blob, offset, section.first_entry_offset))
        {
            sections.clear();
            return false;
        }
        if (version == SECTION_VERSION)
        {
            uint32_t entry_offset_count = 0;
            if (!ReadU64(blob, offset, section.basket_data_end) || !ReadU64(blob, offset, compressed_flag) ||
                !ReadU32(blob, offset, entry_offset_count) ||
                entry_offset_count != section.entry_end - section.entry_begin)
            {
                sections.clear();
                return false;
            }
            section.entry_offsets.reserve(entry_offset_count);
            uint32_t previous_entry_offset = 0;
            for (uint32_t entry_index = 0; entry_index < entry_offset_count; ++entry_index)
            {
                uint32_t entry_offset = 0;
                if (!ReadU32(blob, offset, entry_offset) ||
                    entry_offset < section.uncompressed_begin || entry_offset >= section.uncompressed_end ||
                    (entry_index != 0 && entry_offset <= previous_entry_offset))
                {
                    sections.clear();
                    return false;
                }
                section.entry_offsets.push_back(entry_offset);
                previous_entry_offset = entry_offset;
            }
            if (i == 0)
            {
                basket_data_end = section.basket_data_end;
            }
            else if (section.basket_data_end != basket_data_end)
            {
                sections.clear();
                return false;
            }
        }
        else if (!ReadU64(blob, offset, compressed_flag))
        {
            sections.clear();
            return false;
        }
        if (section.compressed_size == 0 || section.uncompressed_begin >= section.uncompressed_end ||
            section.entry_begin > section.entry_end || section.first_entry_offset < section.uncompressed_begin ||
            section.first_entry_offset > section.uncompressed_end || compressed_flag > 1)
        {
            sections.clear();
            return false;
        }
        if (!section.entry_offsets.empty() &&
            (section.entry_offsets.front() != section.first_entry_offset ||
             section.entry_offsets.back() >= section.basket_data_end))
        {
            sections.clear();
            return false;
        }
        if (i != 0 && (section.compressed_offset < previous_compressed_end ||
                       section.uncompressed_begin != previous_uncompressed_end))
        {
            sections.clear();
            return false;
        }
        if (section.compressed_size > std::numeric_limits<uint64_t>::max() - section.compressed_offset)
        {
            sections.clear();
            return false;
        }
        previous_compressed_end = section.compressed_offset + section.compressed_size;
        previous_uncompressed_end = section.uncompressed_end;
        section.compressed = compressed_flag != 0;
        sections.push_back(std::move(section));
    }
    if (offset != blob.size())
    {
        sections.clear();
        return false;
    }
    if (version == SECTION_VERSION && (basket_data_end == 0 || basket_data_end > previous_uncompressed_end))
    {
        sections.clear();
        return false;
    }
    return !sections.empty();
}

} // namespace duckdb::rootlake
