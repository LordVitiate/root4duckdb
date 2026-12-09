#include "root4duckdb/serialized/root_primitive_decoder.hpp"
#include "root4duckdb/serialized/root_serialized_codec.hpp"

#include "root4duckdb/serialized/root_serialized_codec_utils.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace duckdb::rootlake
{

namespace
{

bool ValidateLayout(const SerializedEntryLayout& layout, SerializedPrimitiveKind& kind, std::string& reason)
{
    kind = layout.primitive_kind == SerializedPrimitiveKind::UNKNOWN ? ClassifySerializedPrimitive(layout.value_type)
                                                                     : layout.primitive_kind;
    if (!layout.value_bytes || kind == SerializedPrimitiveKind::UNKNOWN ||
        serialized_codec::PrimitiveWidth(kind) != layout.value_bytes)
    {
        reason = "serialized primitive type and width are inconsistent";
        return false;
    }
    if (layout.fixed_array_length != 1 || !layout.array_dimensions.empty() || layout.index_depth != 2)
    {
        reason = "nested serialized vector requires scalar primitives and two indices";
        return false;
    }
    return true;
}

template <class VALUE>
void Fail(VALUE& values, std::vector<int32_t>& indices, std::string& reason, const char* message)
{
    values.clear();
    indices.clear();
    reason = message;
}

} // namespace

template <class VALUE>
bool DecodeNestedPrimitiveColumn(const uint8_t* bytes, size_t entry_size, size_t column_offset, uint64_t outer_count,
                                 const SerializedEntryLayout& layout, uint64_t max_values_per_entry,
                                 VALUE& values, std::vector<int32_t>& flat_indices,
                                 std::string& failure_reason, bool collect_indices,
                                 const SelectionSpanSet* selection)
{
    values.clear();
    flat_indices.clear();
    failure_reason.clear();
    SerializedPrimitiveKind kind = SerializedPrimitiveKind::UNKNOWN;
    if (!ValidateLayout(layout, kind, failure_reason))
    {
        return false;
    }
    if (!bytes || column_offset > entry_size)
    {
        failure_reason = "serialized nested vector column is shorter than its ROOT header";
        return false;
    }
    if (outer_count > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()) || outer_count > max_values_per_entry)
    {
        failure_reason = "serialized outer vector count exceeds configured safety limit";
        return false;
    }
    serialized_codec::CheckedByteCursor entry_cursor(bytes + column_offset, entry_size - column_offset);
    uint32_t byte_count = 0;
    if (!entry_cursor.ReadBE32(byte_count))
    {
        failure_reason = "serialized nested vector column is shorter than its ROOT header";
        return false;
    }
    if ((byte_count & serialized_codec::ROOT_BYTE_COUNT_MASK) == 0)
    {
        failure_reason = "serialized nested vector column has no ROOT byte-count marker";
        return false;
    }
    const uint64_t declared_size = (byte_count & serialized_codec::ROOT_BYTE_COUNT_VALUE_MASK) + 4ULL;
    if (declared_size < 6)
    {
        failure_reason = "serialized nested vector column byte-count is shorter than its ROOT header";
        return false;
    }
    if (declared_size > entry_size - column_offset)
    {
        failure_reason = "serialized nested vector column byte-count exceeds its entry";
        return false;
    }
    serialized_codec::CheckedByteCursor column_cursor(bytes + column_offset + 4,
                                                      static_cast<size_t>(declared_size - 4));
    uint16_t version = 0;
    if (!column_cursor.ReadBE16(version))
    {
        failure_reason = "serialized nested vector column version is truncated";
        return false;
    }
    if (version == 0)
    {
        if (!column_cursor.Skip(4))
        {
            failure_reason = "serialized nested vector column checksum is truncated";
            return false;
        }
    }
    uint64_t total_values = 0;
    const bool selective = selection && !selection->IsAll();
    for (uint64_t outer = 0; outer < outer_count; ++outer)
    {
        uint32_t encoded_count = 0;
        if (!column_cursor.ReadBE32(encoded_count))
        {
            Fail(values, flat_indices, failure_reason, "serialized nested vector length is truncated");
            return false;
        }
        // ROOT encodes signed STL lengths in a big-endian 32-bit field.
        // Check the sign bit before converting instead of relying on an
        // implementation-defined unsigned-to-signed narrowing conversion.
        if (encoded_count > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
        {
            Fail(values, flat_indices, failure_reason, "serialized nested vector has a negative element count");
            return false;
        }
        const uint64_t inner_count = encoded_count;
        if (inner_count > max_values_per_entry - total_values ||
            inner_count > std::numeric_limits<uint64_t>::max() / layout.value_bytes ||
            total_values + inner_count > std::numeric_limits<size_t>::max())
        {
            Fail(values, flat_indices, failure_reason,
                 "serialized nested vector value count exceeds configured safety limit");
            return false;
        }
        const uint64_t payload_bytes = inner_count * layout.value_bytes;
        if (payload_bytes > std::numeric_limits<size_t>::max())
        {
            Fail(values, flat_indices, failure_reason, "serialized nested vector payload size overflows size_t");
            return false;
        }
        const uint8_t* payload = nullptr;
        if (!column_cursor.Take(static_cast<size_t>(payload_bytes), payload))
        {
            Fail(values, flat_indices, failure_reason, "serialized nested vector payload is truncated");
            return false;
        }
        if (collect_indices && inner_count > (std::numeric_limits<size_t>::max() - flat_indices.size()) / 2)
        {
            Fail(values, flat_indices, failure_reason, "serialized nested vector index size arithmetic overflow");
            return false;
        }
        const int32_t outer_index = static_cast<int32_t>(outer);
        if (selective && !selection->MayContain(&outer_index, 1))
        {
            total_values += inner_count;
            continue;
        }
        const bool decoded = serialized_codec::PrimitiveDecoder::DecodeRange(kind, values,
            [&](auto& output, auto decode)
            {
                if (!selective)
                {
                    serialized_codec::ReserveGeometric(output, static_cast<size_t>(total_values + inner_count));
                    if (collect_indices)
                    {
                        serialized_codec::ReserveGeometric(flat_indices, flat_indices.size() + inner_count * 2);
                    }
                }
                for (uint64_t inner = 0; inner < inner_count; ++inner)
                {
                    const int32_t coordinates[] = {outer_index, static_cast<int32_t>(inner)};
                    if (selective && !selection->Accept(coordinates, 2))
                    {
                        continue;
                    }
                    output.push_back(decode(payload + inner * layout.value_bytes));
                    if (collect_indices)
                    {
                        flat_indices.push_back(static_cast<int32_t>(outer));
                        flat_indices.push_back(static_cast<int32_t>(inner));
                    }
                }
                return true;
            });
        if (!decoded)
        {
            Fail(values, flat_indices, failure_reason, "unsupported primitive decoder for nested serialized vector");
            return false;
        }
        total_values += inner_count;
    }
    if (column_cursor.Remaining() != 0)
    {
        Fail(values, flat_indices, failure_reason,
             "serialized nested vector column byte-count does not match decoded values");
        return false;
    }
    return true;
}

bool DecodeSerializedNestedPrimitiveVectorColumn(const uint8_t* bytes, size_t entry_size, size_t column_offset,
                                                 uint64_t outer_count, const SerializedEntryLayout& layout,
                                                 uint64_t max_values_per_entry, std::vector<double>& values,
                                                 std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                                 bool collect_indices, const SelectionSpanSet* selection)
{
    return DecodeNestedPrimitiveColumn(bytes, entry_size, column_offset, outer_count, layout, max_values_per_entry,
                                       values, flat_indices, failure_reason, collect_indices, selection);
}

bool DecodeSerializedNestedPrimitiveVectorColumn(const uint8_t* bytes, size_t entry_size, size_t column_offset,
                                                 uint64_t outer_count, const SerializedEntryLayout& layout,
                                                 uint64_t max_values_per_entry, RootNumericBuffer& values,
                                                 std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                                 bool collect_indices, const SelectionSpanSet* selection)
{
    return DecodeNestedPrimitiveColumn(bytes, entry_size, column_offset, outer_count, layout, max_values_per_entry,
                                       values, flat_indices, failure_reason, collect_indices, selection);
}

} // namespace duckdb::rootlake
