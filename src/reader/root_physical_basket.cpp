#include "root4duckdb/reader/root_physical_basket.hpp"

#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/reader/root_block_decoder.hpp"

#include <array>
#include <limits>
#include <utility>

namespace duckdb::rootlake
{
namespace
{

uint16_t ReadU16(const uint8_t* data) noexcept
{
    return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8U) | data[1]);
}

uint32_t ReadU32(const uint8_t* data) noexcept
{
    return (static_cast<uint32_t>(data[0]) << 24U) | (static_cast<uint32_t>(data[1]) << 16U) |
           (static_cast<uint32_t>(data[2]) << 8U) | static_cast<uint32_t>(data[3]);
}

constexpr size_t kBasketPrefixBytes = 18;

TFile* LocateBasket(TBranch* branch, int basket_number, uint64_t& offset, uint32_t& size, std::string& reason)
{
    if (!branch || basket_number < 0 || basket_number > branch->GetWriteBasket() ||
        basket_number >= branch->GetMaxBaskets())
    {
        reason = "physical basket number is invalid";
        return nullptr;
    }
    auto* tree = branch->GetTree();
    auto* file = tree ? tree->GetCurrentFile() : nullptr;
    const Long64_t seek = branch->GetBasketSeek(basket_number);
    if (!file || seek <= 0 ||
        static_cast<uint64_t>(seek) > static_cast<uint64_t>(std::numeric_limits<Long64_t>::max()) -
                                          kBasketPrefixBytes)
    {
        reason = "physical basket has no valid file position";
        return nullptr;
    }
    offset = static_cast<uint64_t>(seek);
    const auto* sizes = branch->GetBasketBytes();
    size = sizes && sizes[basket_number] > 0 ? static_cast<uint32_t>(sizes[basket_number]) : 0;
    return file;
}

bool ValidRecordRange(TFile* file, uint64_t offset, uint32_t size, std::string& reason)
{
    const auto end = file->GetEND();
    if (size < kBasketPrefixBytes || size > static_cast<uint32_t>(std::numeric_limits<Int_t>::max()) ||
        size > static_cast<uint64_t>(std::numeric_limits<Long64_t>::max()) - offset ||
        (end > 0 && (offset > static_cast<uint64_t>(end) || size > static_cast<uint64_t>(end) - offset)))
    {
        reason = "invalid ROOT physical basket record sizes";
        return false;
    }
    return true;
}

bool ParseBasketInfo(TFile* file, int number, uint64_t offset, uint32_t expected_size, const uint8_t* prefix,
                     RootPhysicalBasketInfo& info, std::string& reason)
{
    const uint32_t nbytes = ReadU32(prefix);
    const uint32_t object_length = ReadU32(prefix + 6);
    const uint32_t key_length = ReadU16(prefix + 14);
    if (nbytes <= key_length || key_length < kBasketPrefixBytes || !object_length ||
        object_length > static_cast<uint32_t>(std::numeric_limits<Int_t>::max()) ||
        (expected_size && nbytes != expected_size) || !ValidRecordRange(file, offset, nbytes, reason))
    {
        reason = "invalid ROOT physical basket record sizes";
        return false;
    }
    info = {number, offset, key_length, nbytes, object_length};
    return true;
}

bool InspectBasket(TFile* file, int number, uint64_t offset, uint32_t expected_size,
                   RootPhysicalBasketInfo& info, std::string& reason)
{
    std::array<uint8_t, kBasketPrefixBytes> prefix{};
    return ValidRecordRange(file, offset, expected_size ? expected_size : kBasketPrefixBytes, reason) &&
           ReadRootPhysicalBytes(file, offset, prefix.size(), prefix.data(), reason) &&
           ParseBasketInfo(file, number, offset, expected_size, prefix.data(), info, reason);
}

} // namespace

bool RootPhysicalBasket::Inspect(TBranch* branch, int basket_number, std::string& reason)
{
    Reset();
    uint64_t offset = 0;
    uint32_t size = 0;
    auto* file = LocateBasket(branch, basket_number, offset, size, reason);
    return file && InspectBasket(file, basket_number, offset, size, info, reason);
}

bool RootPhysicalBasket::Load(TBranch* branch, int basket_number, uint64_t basket_entry_begin,
                              uint64_t basket_entry_end, std::string& reason)
{
    Reset();
    uint64_t offset = 0;
    uint32_t size = 0;
    auto* file = LocateBasket(branch, basket_number, offset, size, reason);
    if (!file)
    {
        return false;
    }
    if (!size)
    {
        if (!InspectBasket(file, basket_number, offset, 0, info, reason))
        {
            return false;
        }
        size = info.compressed_size;
    }
    if (!ValidRecordRange(file, offset, size, reason))
    {
        return false;
    }
    std::vector<uint8_t> record(size);
    if (!ReadRootPhysicalBytes(file, offset, record.size(), record.data(), reason) ||
        !ParseBasketInfo(file, basket_number, offset, size, record.data(), info, reason))
    {
        return false;
    }
    auto* header = record.data();
    const size_t header_size = info.key_length;
    if (header_size < 19)
    {
        reason = "ROOT physical basket header is too short";
        return false;
    }
    size_t position = header_size - 17;
    uint32_t buffer_size = ReadU32(header + position);
    const uint32_t raw_capacity = ReadU32(header + position + 4);
    uint32_t entry_offset_capacity = raw_capacity;
    uint8_t io_bits = 0;
    if (raw_capacity & 0x80000000U)
    {
        if (header_size < 20 || raw_capacity == 0x80000000U)
        {
            reason = "invalid physical basket entry offset capacity";
            return false;
        }
        --position;
        buffer_size = ReadU32(header + position);
        entry_offset_capacity = static_cast<uint32_t>(0U - ReadU32(header + position + 4));
        io_bits = header[position + 8];
    }
    const uint32_t entry_count = ReadU32(header + position + 8 + (io_bits != 0));
    const uint32_t last = ReadU32(header + position + 12 + (io_bits != 0));
    const uint8_t flag = header[header_size - 1];
    if (buffer_size > static_cast<uint32_t>(std::numeric_limits<Int_t>::max()) ||
        entry_offset_capacity > static_cast<uint32_t>(std::numeric_limits<Int_t>::max()) ||
        entry_count > static_cast<uint32_t>(std::numeric_limits<Int_t>::max()) ||
        basket_entry_end < basket_entry_begin ||
        static_cast<uint64_t>(entry_count) != basket_entry_end - basket_entry_begin ||
        last < info.key_length || last - info.key_length > info.uncompressed_size ||
        (io_bits & ~static_cast<uint8_t>(1U)) || (flag != 0 && flag != 80))
    {
        reason = "unsupported or inconsistent physical TBasket header";
        return false;
    }
    data_end = last - info.key_length;
    const size_t compressed_length = info.compressed_size - info.key_length;
    auto* input = record.data() + info.key_length;
    payload.resize(info.uncompressed_size);
    if (compressed_length == payload.size())
    {
        if (!DecodeRootBlock(input, compressed_length, payload.data(), payload.size(), false,
                             DecodeRootOtherCodec, reason))
        {
            return false;
        }
        RootCompressedSection section;
        section.compressed_offset = info.physical_offset + info.key_length;
        section.compressed_size = compressed_length;
        section.uncompressed_end = payload.size();
        section.compressed = false;
        sections.push_back(std::move(section));
    }
    else
    {
        size_t source_cursor = 0;
        size_t target_cursor = 0;
        while (source_cursor < compressed_length)
        {
            if (compressed_length - source_cursor < ROOT_ZIP_HEADER_SIZE)
            {
                reason = "physical basket has a truncated ROOT compression section";
                return false;
            }
            int compressed_section = 0;
            int raw_section = 0;
            if (R__unzip_header(&compressed_section, input + source_cursor, &raw_section) != 0 ||
                compressed_section <= static_cast<int>(ROOT_ZIP_HEADER_SIZE) || raw_section <= 0 ||
                static_cast<size_t>(compressed_section) > compressed_length - source_cursor ||
                static_cast<size_t>(raw_section) > payload.size() - target_cursor)
            {
                reason = "physical basket has invalid ROOT compression section sizes";
                return false;
            }
            if (!DecodeRootBlock(input + source_cursor, static_cast<size_t>(compressed_section),
                                 payload.data() + target_cursor, static_cast<size_t>(raw_section), true,
                                 DecodeRootOtherCodec, reason))
            {
                return false;
            }
            RootCompressedSection section;
            section.compressed_offset = info.physical_offset + info.key_length + source_cursor;
            section.compressed_size = static_cast<size_t>(compressed_section);
            section.uncompressed_begin = target_cursor;
            section.uncompressed_end = target_cursor + static_cast<size_t>(raw_section);
            sections.push_back(std::move(section));
            source_cursor += static_cast<size_t>(compressed_section);
            target_cursor += static_cast<size_t>(raw_section);
        }
        if (source_cursor != compressed_length || target_cursor != payload.size())
        {
            reason = "ROOT compression sections do not cover the physical basket";
            return false;
        }
    }
    const uint64_t count = static_cast<uint64_t>(entry_count);
    offsets.reserve(static_cast<size_t>(count));
    if (flag == 80 && branch->GetEntryOffsetLen() > 0)
    {
        reason = "physical basket requires a generated variable entry offset map";
        return false;
    }
    if (branch->GetEntryOffsetLen() == 0)
    {
        if (count > 0 && (entry_offset_capacity == 0 ||
                          static_cast<uint64_t>(entry_offset_capacity) * count != data_end))
        {
            reason = "physical basket fixed entry width differs from its data size";
            return false;
        }
        const uint64_t stride = entry_offset_capacity;
        for (uint64_t i = 0; i < count; ++i)
        {
            offsets.push_back(static_cast<uint32_t>(i * stride));
        }
    }
    else
    {
        if (data_end > payload.size() || payload.size() - data_end < 4 ||
            static_cast<uint64_t>(ReadU32(payload.data() + data_end)) != count + 1 ||
            count + 1 > (payload.size() - data_end - 4) / 4)
        {
            reason = "physical basket has no valid decompressed entry offset array";
            return false;
        }
        uint64_t last_offset = 0;
        for (uint64_t i = 0; i < count; ++i)
        {
            const uint32_t raw = ReadU32(payload.data() + data_end + 4 + 4 * i);
            if (i == 0 && raw != ((io_bits & 1U) ? 0U : info.key_length))
            {
                reason = "physical basket first entry offset is invalid";
                return false;
            }
            const uint64_t offset = (io_bits & 1U) ? (i ? last_offset + raw : 0) :
                                     static_cast<uint64_t>(raw);
            if (offset < ((io_bits & 1U) ? 0 : info.key_length) ||
                offset > static_cast<uint64_t>(data_end) + ((io_bits & 1U) ? 0 : info.key_length))
            {
                reason = "physical basket entry offsets lie outside the data region";
                return false;
            }
            const uint64_t local = (io_bits & 1U) ? offset : offset - info.key_length;
            if (local > data_end || (i && local < offsets.back()))
            {
                reason = "physical basket entry offsets are not ordered";
                return false;
            }
            offsets.push_back(static_cast<uint32_t>(local));
            last_offset = local;
        }
    }
    size_t first = 0;
    for (auto& section : sections)
    {
        const size_t start = first;
        while (first < offsets.size() && offsets[first] < section.uncompressed_end)
        {
            ++first;
        }
        section.entry_begin = basket_entry_begin + start;
        section.entry_end = basket_entry_begin + first;
        section.first_entry_offset = start < offsets.size() ? offsets[start] : section.uncompressed_end;
        section.basket_data_end = data_end;
        section.entry_offsets.assign(offsets.begin() + static_cast<std::ptrdiff_t>(start),
                                     offsets.begin() + static_cast<std::ptrdiff_t>(first));
    }
    return true;
}

bool RootPhysicalBasket::EntrySlice(uint64_t local_entry, uint64_t max_entry_bytes, const uint8_t*& bytes,
                                    size_t& size, std::string& reason) const
{
    bytes = nullptr;
    size = 0;
    if (local_entry >= offsets.size())
    {
        reason = "physical entry is outside the basket offset array";
        return false;
    }
    const size_t start = offsets[static_cast<size_t>(local_entry)];
    const size_t end = local_entry + 1 < offsets.size() ? offsets[static_cast<size_t>(local_entry + 1)] : data_end;
    if (end < start || end > data_end || end - start > max_entry_bytes)
    {
        reason = "physical entry exceeds safe decompressed bounds";
        return false;
    }
    bytes = payload.data() + start;
    size = end - start;
    return true;
}

void RootPhysicalBasket::Reset() noexcept
{
    info = {};
    payload.clear();
    offsets.clear();
    sections.clear();
    data_end = 0;
}

const RootPhysicalBasketInfo& RootPhysicalBasket::Info() const noexcept
{
    return info;
}

const std::vector<RootCompressedSection>& RootPhysicalBasket::Sections() const noexcept
{
    return sections;
}

bool RootPhysicalBasket::Loaded() const noexcept
{
    return !payload.empty();
}

} // namespace duckdb::rootlake
