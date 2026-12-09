#include "root4duckdb/reader/root_compressed_sections.hpp"
#include "root4duckdb/reader/root_block_decoder.hpp"

#include "root4duckdb/core/root_headers.hpp"

#include <algorithm>
#include <limits>

namespace duckdb::rootlake
{

namespace
{

constexpr uint32_t ROOT_BYTE_COUNT_MASK = 0x40000000U;
constexpr uint32_t ROOT_BYTE_COUNT_VALUE_MASK = 0x3FFFFFFFU;

uint32_t ReadBigEndianU32(const uint8_t* data) noexcept
{
    return (static_cast<uint32_t>(data[0]) << 24U) | (static_cast<uint32_t>(data[1]) << 16U) |
           (static_cast<uint32_t>(data[2]) << 8U) | static_cast<uint32_t>(data[3]);
}

} // namespace

void RootCompressedSectionReader::Bind(TBranch* branch_p) noexcept
{
    Reset();
    branch = branch_p;
}

void RootCompressedSectionReader::SetMap(const std::string& blob)
{
    if (blob == map_blob)
    {
        return;
    }
    map_blob = blob;
    sections.clear();
    buffer.clear();
    active = false;
    if (!blob.empty() && !DeserializeRootCompressedSectionMap(blob, sections))
    {
        map_blob.clear();
        sections.clear();
    }
}

bool RootCompressedSectionReader::HasMap() const noexcept
{
    return !sections.empty();
}

void RootCompressedSectionReader::Reset() noexcept
{
    branch = nullptr;
    map_blob.clear();
    sections.clear();
    buffer.clear();
    first_section = 0;
    next_section = 0;
    buffer_begin = 0;
    active = false;
}

RootSectionReadResult RootCompressedSectionReader::EntrySlice(uint64_t entry, uint64_t max_entry_bytes,
                                                              const uint8_t*& begin, size_t& size,
                                                              bool& loaded_new_data, uint64_t& compressed_bytes,
                                                              std::string& failure_reason)
{
    begin = nullptr;
    size = 0;
    loaded_new_data = false;
    compressed_bytes = 0;
    if (!branch || sections.empty())
    {
        return RootSectionReadResult::NOT_APPLICABLE;
    }
    const auto found = std::find_if(sections.begin(), sections.end(), [entry](const auto& section)
                                    { return entry >= section.entry_begin && entry < section.entry_end; });
    if (found == sections.end())
    {
        return RootSectionReadResult::FALLBACK;
    }
    const size_t section_index = static_cast<size_t>(found - sections.begin());
    if (!active || section_index != first_section)
    {
        buffer.clear();
        first_section = section_index;
        next_section = section_index;
        buffer_begin = found->uncompressed_begin;
        active = true;
        if (!LoadSection(section_index, max_entry_bytes, compressed_bytes, failure_reason))
        {
            active = false;
            return RootSectionReadResult::FALLBACK;
        }
        loaded_new_data = true;
    }
    if (!found->entry_offsets.empty())
    {
        const uint64_t local_entry = entry - found->entry_begin;
        if (local_entry >= found->entry_offsets.size())
        {
            failure_reason = "ROOT section exact entry offset is absent";
            return RootSectionReadResult::FALLBACK;
        }
        const uint64_t cursor = found->entry_offsets[static_cast<size_t>(local_entry)];
        uint64_t end_offset = found->basket_data_end;
        if (local_entry + 1 < found->entry_offsets.size())
        {
            end_offset = found->entry_offsets[static_cast<size_t>(local_entry + 1)];
        }
        else
        {
            for (size_t index = section_index + 1; index < sections.size(); ++index)
            {
                if (!sections[index].entry_offsets.empty())
                {
                    if (sections[index].entry_begin != entry + 1)
                    {
                        failure_reason = "ROOT section exact entry offsets are discontinuous";
                        return RootSectionReadResult::FALLBACK;
                    }
                    end_offset = sections[index].entry_offsets.front();
                    break;
                }
            }
        }
        if (end_offset <= cursor || end_offset - cursor > max_entry_bytes ||
            !EnsureUncompressed(end_offset, max_entry_bytes, compressed_bytes, failure_reason))
        {
            if (failure_reason.empty())
            {
                failure_reason = "ROOT section exact entry exceeds configured safety limit";
            }
            return RootSectionReadResult::FALLBACK;
        }
        const auto final_offset = cursor - buffer_begin;
        const auto entry_size = end_offset - cursor;
        if (final_offset > buffer.size() || entry_size > buffer.size() - static_cast<size_t>(final_offset))
        {
            failure_reason = "ROOT section exact entry slice is outside the decompressed window";
            return RootSectionReadResult::FALLBACK;
        }
        begin = buffer.data() + static_cast<size_t>(final_offset);
        size = static_cast<size_t>(entry_size);
        loaded_new_data = loaded_new_data || compressed_bytes != 0;
        return RootSectionReadResult::SUCCESS;
    }

    uint64_t cursor = found->first_entry_offset;
    uint64_t current_entry = found->entry_begin;
    while (current_entry <= entry)
    {
        if (cursor > std::numeric_limits<uint64_t>::max() - sizeof(uint32_t) ||
            !EnsureUncompressed(cursor + sizeof(uint32_t), max_entry_bytes, compressed_bytes, failure_reason))
        {
            return RootSectionReadResult::FALLBACK;
        }
        const auto local_offset = cursor - buffer_begin;
        if (local_offset > buffer.size() || buffer.size() - static_cast<size_t>(local_offset) < sizeof(uint32_t))
        {
            failure_reason = "ROOT section entry header is outside the decompressed window";
            return RootSectionReadResult::FALLBACK;
        }
        const uint32_t raw = ReadBigEndianU32(buffer.data() + static_cast<size_t>(local_offset));
        if ((raw & ROOT_BYTE_COUNT_MASK) == 0)
        {
            failure_reason = "ROOT section entry has no framed byte count";
            return RootSectionReadResult::FALLBACK;
        }
        const uint64_t entry_size = static_cast<uint64_t>(raw & ROOT_BYTE_COUNT_VALUE_MASK) + sizeof(uint32_t);
        if (entry_size > max_entry_bytes || cursor > std::numeric_limits<uint64_t>::max() - entry_size ||
            !EnsureUncompressed(cursor + entry_size, max_entry_bytes, compressed_bytes, failure_reason))
        {
            if (failure_reason.empty())
            {
                failure_reason = "ROOT section entry exceeds configured safety limit";
            }
            return RootSectionReadResult::FALLBACK;
        }
        if (current_entry == entry)
        {
            const auto final_offset = cursor - buffer_begin;
            if (final_offset > buffer.size() || entry_size > buffer.size() - static_cast<size_t>(final_offset))
            {
                failure_reason = "ROOT section entry slice is outside the decompressed window";
                return RootSectionReadResult::FALLBACK;
            }
            begin = buffer.data() + static_cast<size_t>(final_offset);
            size = static_cast<size_t>(entry_size);
            loaded_new_data = loaded_new_data || compressed_bytes != 0;
            return RootSectionReadResult::SUCCESS;
        }
        cursor += entry_size;
        ++current_entry;
    }
    return RootSectionReadResult::FALLBACK;
}

bool RootCompressedSectionReader::LoadSection(size_t index, uint64_t max_entry_bytes, uint64_t& compressed_bytes,
                                              std::string& failure_reason)
{
    if (!branch || index >= sections.size())
    {
        failure_reason = "ROOT compressed section index is outside the physical map";
        return false;
    }
    auto* tree = branch->GetTree();
    auto* file = tree ? tree->GetCurrentFile() : nullptr;
    const auto& section = sections[index];
    if (!file || section.uncompressed_end - section.uncompressed_begin >
                     static_cast<uint64_t>(std::numeric_limits<size_t>::max()) - buffer.size())
    {
        failure_reason = "ROOT compressed section output exceeds addressable memory";
        return false;
    }
    const auto output_size = section.uncompressed_end - section.uncompressed_begin;
    if (max_entry_bytes > std::numeric_limits<uint64_t>::max() - static_cast<uint64_t>(kMAXZIPBUF))
    {
        failure_reason = "configured ROOT entry limit exceeds supported section window";
        return false;
    }
    const uint64_t section_limit = static_cast<uint64_t>(kMAXZIPBUF) + max_entry_bytes;
    if (buffer.size() > section_limit || output_size > section_limit - buffer.size())
    {
        failure_reason = "ROOT compressed section window exceeds configured entry limit";
        return false;
    }
    std::vector<uint8_t> input;
    if (section.compressed_size > static_cast<uint64_t>(input.max_size()))
    {
        failure_reason = "ROOT compressed section input exceeds addressable memory";
        return false;
    }
    input.resize(static_cast<size_t>(section.compressed_size));
    if (!ReadRootPhysicalBytes(file, section.compressed_offset, section.compressed_size, input.data(), failure_reason))
    {
        return false;
    }
    const size_t old_size = buffer.size();
    buffer.resize(old_size + static_cast<size_t>(output_size));
    if (!DecodeRootBlock(input.data(), input.size(), buffer.data() + old_size, static_cast<size_t>(output_size),
                         section.compressed, DecodeRootOtherCodec, failure_reason))
    {
        buffer.resize(old_size);
        return false;
    }
    if (section.compressed_size > std::numeric_limits<uint64_t>::max() - compressed_bytes)
    {
        failure_reason = "ROOT compressed section byte counter overflow";
        return false;
    }
    compressed_bytes += section.compressed_size;
    next_section = index + 1;
    return true;
}

bool RootCompressedSectionReader::EnsureUncompressed(uint64_t end_offset, uint64_t max_entry_bytes,
                                                     uint64_t& compressed_bytes, std::string& failure_reason)
{
    if (end_offset < buffer_begin)
    {
        failure_reason = "ROOT section request precedes the decompressed window";
        return false;
    }
    while (end_offset - buffer_begin > buffer.size())
    {
        if (next_section >= sections.size() ||
            sections[next_section].uncompressed_begin != buffer_begin + static_cast<uint64_t>(buffer.size()) ||
            !LoadSection(next_section, max_entry_bytes, compressed_bytes, failure_reason))
        {
            return false;
        }
    }
    return true;
}

} // namespace duckdb::rootlake
