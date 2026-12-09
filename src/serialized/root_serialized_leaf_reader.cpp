#include "root4duckdb/serialized/root_primitive_decoder.hpp"
#include "root4duckdb/serialized/root_serialized_leaf_reader.hpp"

#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/serialized/root_serialized_codec_utils.hpp"

#include <cstring>
#include <algorithm>
#include <limits>
#include <utility>

namespace duckdb::rootlake
{
namespace
{

void AppendFixedCoordinates(uint64_t flat, const std::vector<uint32_t>& dimensions, std::vector<int32_t>& indices)
{
    if (dimensions.empty())
    {
        indices.push_back(static_cast<int32_t>(flat));
        return;
    }
    const auto begin = indices.size();
    indices.resize(begin + dimensions.size());
    for (size_t reverse = dimensions.size(); reverse > 0; --reverse)
    {
        const auto dimension = reverse - 1;
        indices[begin + dimension] = static_cast<int32_t>(flat % dimensions[dimension]);
        flat /= dimensions[dimension];
    }
}

} // namespace

SerializedLeafReader::~SerializedLeafReader() noexcept
{
    Reset();
}

SerializedLeafReader::SerializedLeafReader(SerializedLeafReader&& other) noexcept
{
    *this = std::move(other);
}

SerializedLeafReader& SerializedLeafReader::operator=(SerializedLeafReader&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    Reset();
    branch = other.branch;
    leaf = other.leaf;
    leaf_scratch = std::move(other.leaf_scratch);
    leaf_scratch_capacity = other.leaf_scratch_capacity;
    leaf_make_class = other.leaf_make_class;
    other.branch = nullptr;
    other.leaf = nullptr;
    other.leaf_scratch_capacity = 0;
    other.leaf_make_class = false;
    return *this;
}

void SerializedLeafReader::Bind(TBranch* branch_p)
{
    Reset();
    branch = branch_p;
    auto* leaves = branch ? branch->GetListOfLeaves() : nullptr;
    leaf = leaves && leaves->GetEntries() == 1 ? dynamic_cast<TLeaf*>(leaves->At(0)) : nullptr;
}

void SerializedLeafReader::ReleaseBindings() noexcept
{
    try
    {
        if (leaf && branch && (leaf_make_class || leaf_scratch_capacity))
        {
            branch->ResetAddress();
        }
        if (leaf_make_class && branch)
        {
            if (auto* branch_element = dynamic_cast<TBranchElement*>(branch))
            {
                branch_element->SetMakeClass(false);
            }
        }
    }
    catch (...)
    {
        // Cleanup is noexcept and ROOT may invoke third-party streamer code here.
    }
    leaf_make_class = false;
    leaf_scratch.clear();
    leaf_scratch_capacity = 0;
}

void SerializedLeafReader::Reset() noexcept
{
    ReleaseBindings();
    branch = nullptr;
    leaf = nullptr;
}

bool SerializedLeafReader::Decode(const uint8_t* bytes, size_t entry_size, const SerializedReadPlan& plan,
                                  const SerializedEntryLayout& layout, uint64_t max_values_per_entry,
                                  RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                                  std::string& failure_reason, bool collect_indices,
                                  const SelectionSpanSet* selection, SerializedReadCounters& counters)
{
    values.clear();
    flat_indices.clear();
    const auto* projection = std::get_if<SerializedLeafBranchProjection>(&plan.projection);
    if (projection && projection->framed_vector)
    {
        const bool decoded = DecodeSerializedPrimitiveVectorEntry(bytes, entry_size, layout, max_values_per_entry,
                                                                  values, flat_indices, failure_reason,
                                                                  collect_indices, selection);
        if (decoded)
        {
            counters.serialized_bytes += entry_size;
        }
        return decoded;
    }
    if (!branch || !leaf)
    {
        failure_reason = "serialized primitive branch has no unique ROOT leaf";
        return false;
    }
    uint64_t fixed_length = 1;
    std::vector<uint32_t> fixed_dimensions;
    size_t container_depth = 0;
    for (const auto& level : plan.projection_levels)
    {
        container_depth += level.is_container ? 1U : 0U;
        if (level.is_fixed_array)
        {
            fixed_length = level.fixed_array_length;
            fixed_dimensions = level.array_dimensions;
        }
    }
    if (container_depth > 1 || !fixed_length)
    {
        failure_reason = "primitive physical branch has an unsupported array shape";
        return false;
    }
    const std::string leaf_type = leaf->GetTypeName() ? leaf->GetTypeName() : "";
    const bool packed_float = leaf_type == "Float16_t" || leaf_type == "Double32_t";
    auto* branch_element = packed_float ? dynamic_cast<TBranchElement*>(branch) : nullptr;
    auto* streamer = branch_element ? branch_element->GetInfo() : nullptr;
    auto* elements = streamer ? streamer->GetElements() : nullptr;
    const int element_id = branch_element ? branch_element->GetID() : -1;
    auto* element = elements && element_id >= 0 && element_id < elements->GetEntries()
                        ? dynamic_cast<TStreamerElement*>(elements->At(element_id))
                        : nullptr;
    uint64_t wire_width = serialized_codec::PrimitiveWidth(layout.primitive_kind);
    if (packed_float)
    {
        const bool compact = element && element->GetFactor() == 0 &&
                             (leaf_type == "Float16_t" || element->GetXmin() >= 1);
        wire_width = element ? (compact ? 3 : 4) : 0;
    }
    if ((!packed_float && !wire_width) || (wire_width && entry_size % wire_width != 0))
    {
        failure_reason = "primitive physical branch has inconsistent serialized value width";
        return false;
    }
    const uint64_t count = wire_width ? entry_size / wire_width : fixed_length;
    if (count > max_values_per_entry || count > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()) ||
        count % fixed_length != 0)
    {
        failure_reason = "primitive physical branch value count exceeds its bounds";
        return false;
    }
    if (packed_float && !element &&
        (leaf->GetLeafCount() || (branch_element &&
                                  (branch_element->GetBranchCount() || branch_element->GetBranchCount2()))))
    {
        failure_reason = "packed floating-point array requires explicit serialized count metadata";
        return false;
    }
    const bool selective = selection && !selection->IsAll();
    if (selective && packed_float && !element)
    {
        failure_reason = "packed leaf has no safe direct serialized element layout for selection";
        return false;
    }
    std::vector<int32_t> coordinates;
    coordinates.reserve(plan.index_depth);
    const auto selected = [&](uint64_t index)
    {
        if (!selective)
        {
            return true;
        }
        coordinates.clear();
        if (container_depth)
        {
            coordinates.push_back(static_cast<int32_t>(index / fixed_length));
        }
        if (fixed_length > 1)
        {
            AppendFixedCoordinates(index % fixed_length, fixed_dimensions, coordinates);
        }
        return selection->Accept(coordinates);
    };
    if (collect_indices)
    {
        if (plan.index_depth && count > flat_indices.max_size() / plan.index_depth)
        {
            failure_reason = "primitive branch indices exceed addressable capacity";
            return false;
        }
        if (!selective)
        {
            flat_indices.reserve(static_cast<size_t>(count * plan.index_depth));
        }
    }
    if (packed_float && count)
    {
        if (!selective)
        {
            if (leaf_type == "Float16_t")
            {
                values.Bind<float>().reserve(static_cast<size_t>(count));
            }
            else
            {
                values.Bind<double>().reserve(static_cast<size_t>(count));
            }
        }
        if (entry_size > static_cast<size_t>(std::numeric_limits<Int_t>::max()))
        {
            failure_reason = "packed leaf exceeds ROOT buffer limits";
            return false;
        }
        TBufferFile buffer(TBuffer::kRead, static_cast<Int_t>(entry_size), const_cast<uint8_t*>(bytes), kFALSE);
        if (element)
        {
            for (uint64_t i = 0; i < count; ++i)
            {
                if (!selected(i))
                {
                    const Int_t current_offset = buffer.Length();
                    if (current_offset < 0 ||
                        wire_width > static_cast<uint64_t>(std::numeric_limits<Int_t>::max() - current_offset))
                    {
                        failure_reason = "packed leaf skip exceeds ROOT buffer limits";
                        return false;
                    }
                    buffer.SetBufferOffset(static_cast<Int_t>(static_cast<uint64_t>(current_offset) + wire_width));
                    continue;
                }
                if (leaf_type == "Float16_t")
                {
                    float value = 0;
                    buffer.ReadFloat16(&value, element);
                    values.AppendNative(value);
                }
                else
                {
                    double value = 0;
                    buffer.ReadDouble32(&value, element);
                    values.AppendNative(value);
                }
            }
        }
        else
        {
            if (!EnsureScratch(count, plan, max_values_per_entry, failure_reason))
            {
                return false;
            }
            leaf->ReadBasket(buffer);
            branch->ResetAddress();
            for (uint64_t i = 0; i < count; ++i)
            {
                if (leaf_type == "Float16_t")
                {
                    float value = 0;
                    std::memcpy(&value, reinterpret_cast<const uint8_t*>(leaf_scratch.data()) + i * sizeof(value),
                                sizeof(value));
                    values.AppendNative(value);
                }
                else
                {
                    double value = 0;
                    std::memcpy(&value, reinterpret_cast<const uint8_t*>(leaf_scratch.data()) + i * sizeof(value),
                                sizeof(value));
                    values.AppendNative(value);
                }
            }
        }
        if (buffer.Length() != static_cast<Int_t>(entry_size))
        {
            failure_reason = "packed leaf reader consumed " + std::to_string(buffer.Length()) + " of " +
                             std::to_string(entry_size) + " physical entry bytes";
            return false;
        }
    }
    else if (count)
    {
        const bool decoded = serialized_codec::PrimitiveDecoder::DecodeRange(layout.primitive_kind, values,
            [&](auto& output, auto decode)
            {
                if (!selective)
                {
                    output.reserve(static_cast<size_t>(count));
                }
                for (uint64_t i = 0; i < count; ++i)
                {
                    if (selected(i))
                    {
                        output.push_back(decode(bytes + i * wire_width));
                    }
                }
                return true;
            });
        if (!decoded)
        {
            failure_reason = "primitive physical branch has unsupported serialized type";
            return false;
        }
    }
    for (uint64_t i = 0; collect_indices && i < count; ++i)
    {
        if (!selected(i))
        {
            continue;
        }
        if (container_depth)
        {
            flat_indices.push_back(static_cast<int32_t>(i / fixed_length));
        }
        if (fixed_length > 1)
        {
            AppendFixedCoordinates(i % fixed_length, fixed_dimensions, flat_indices);
        }
    }
    counters.serialized_bytes += entry_size;
    return true;
}

bool SerializedLeafReader::EnsureScratch(uint64_t value_count, const SerializedReadPlan& plan,
                                         uint64_t max_values_per_entry, std::string& failure_reason)
{
    if (!branch || !leaf || !plan.value_bytes)
    {
        failure_reason = "serialized primitive branch has no scratch type metadata";
        return false;
    }
    if (auto* branch_element = dynamic_cast<TBranchElement*>(branch); branch_element && !leaf_make_class)
    {
        leaf_make_class = branch_element->SetMakeClass(true);
        if (!leaf_make_class)
        {
            failure_reason = "ROOT cannot decompose the primitive TBranchElement into private scratch";
            return false;
        }
        branch_element->ResetAddress();
    }
    if (value_count > max_values_per_entry || value_count > std::numeric_limits<uint64_t>::max() / plan.value_bytes)
    {
        failure_reason = "primitive physical branch value count exceeds configured safety limit";
        return false;
    }
    const uint64_t byte_count = std::max<uint64_t>(1, value_count * plan.value_bytes);
    const uint64_t alignment = sizeof(std::max_align_t);
    const uint64_t word_count = byte_count / alignment + (byte_count % alignment != 0);
    if (word_count > static_cast<uint64_t>(std::numeric_limits<size_t>::max()))
    {
        failure_reason = "primitive physical branch scratch size exceeds host limits";
        return false;
    }
    if (value_count > leaf_scratch_capacity)
    {
        leaf_scratch.resize(static_cast<size_t>(word_count));
        leaf_scratch_capacity = value_count;
    }
    branch->SetAddress(leaf_scratch.data());
    return true;
}

} // namespace duckdb::rootlake
