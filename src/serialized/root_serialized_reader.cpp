#include "root4duckdb/serialized/root_serialized_reader.hpp"

#include "root4duckdb/serialized/root_serialized_codec_utils.hpp"

#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_headers.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <exception>
#include <stdexcept>
#include <utility>

namespace duckdb::rootlake
{

SerializedBasketReader::SerializedBasketReader() = default;
SerializedBasketReader::~SerializedBasketReader() noexcept
{
    Reset();
}

SerializedBasketReader::SerializedBasketReader(SerializedBasketReader&& other) noexcept
{
    *this = std::move(other);
}

SerializedBasketReader& SerializedBasketReader::operator=(SerializedBasketReader&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    Reset();
    branch = other.branch;
    plan = std::move(other.plan);
    layout = std::move(other.layout);
    page_cursor = std::move(other.page_cursor);
    max_entry_bytes = other.max_entry_bytes;
    max_values_per_entry = other.max_values_per_entry;
    outer_collection_scratch = other.outer_collection_scratch;
    owns_outer_collection_scratch = other.owns_outer_collection_scratch;
    leaf_reader = std::move(other.leaf_reader);
    shared_basket_cache = std::move(other.shared_basket_cache);
    resolved_element_version = other.resolved_element_version;
    resolved_prefix_element_ids = std::move(other.resolved_prefix_element_ids);
    nested_fixed_layout_cache = std::move(other.nested_fixed_layout_cache);
    cached_action_sequence = std::move(other.cached_action_sequence);
    observed_memberwise_header = other.observed_memberwise_header;
    counters = other.counters;
    other.branch = nullptr;
    other.outer_collection_scratch = nullptr;
    other.owns_outer_collection_scratch = false;
    other.resolved_element_version = -1;
    other.nested_fixed_layout_cache = {};
    other.page_cursor.Reset();
    other.observed_memberwise_header = 0;
    other.counters = {};
    return *this;
}

void SerializedBasketReader::Bind(TBranch* branch_p, SerializedReadPlan plan_p, uint64_t max_entry_bytes_p,
                                  uint64_t max_values_per_entry_p,
                                  std::shared_ptr<SerializedBasketCache> shared_basket_cache_p)
{
    Reset();
    branch = branch_p;
    shared_basket_cache = std::move(shared_basket_cache_p);
    if (!shared_basket_cache)
    {
        shared_basket_cache = std::make_shared<SerializedBasketCache>();
    }
    shared_basket_cache->Bind(branch);
    plan = std::move(plan_p);
    layout = {};
    layout.value_type = plan.value_type;
    layout.primitive_kind = ClassifySerializedPrimitive(plan.value_type);
    layout.bytes_before_value_per_element = plan.bytes_before_value_per_element;
    layout.value_bytes = plan.value_bytes;
    layout.fixed_array_length = plan.fixed_array_length;
    layout.array_dimensions = plan.array_dimensions;
    layout.index_depth = plan.index_depth;
    max_entry_bytes = std::max<uint64_t>(12, max_entry_bytes_p);
    max_values_per_entry = std::max<uint64_t>(1, max_values_per_entry_p);
    const bool uses_root_scratch = plan.Is(SerializedProjectionKind::ROOT_SELECTED_SUBTREE) ||
                                   plan.Is(SerializedProjectionKind::COLLECTION_BRANCH);
    auto* scratch_class = uses_root_scratch ? plan.scratch_class : plan.outer_container_class;
    if ((IsSerializedNestedProjection(plan.Kind()) || uses_root_scratch) && scratch_class)
    {
        outer_collection_scratch = scratch_class->New();
        owns_outer_collection_scratch = outer_collection_scratch != nullptr;
    }
    if (plan.Is(SerializedProjectionKind::LEAF_BRANCH))
    {
        leaf_reader.Bind(branch);
    }
    RootDebug("SERIALIZED.BIND",
              "path=" + plan.logical_path + " branch=" + (branch && branch->GetName() ? branch->GetName() : "none") +
                  " supported=" + (plan.Supported() ? "true" : "false") + " type=" + plan.value_type +
                  " projection=" + SerializedProjectionName(plan.Kind()) +
                  " prefix_bytes=" + std::to_string(plan.bytes_before_value_per_element));
}

void SerializedBasketReader::ReleaseBindings() noexcept
{
    leaf_reader.ReleaseBindings();
}

void SerializedBasketReader::SetPhysicalSectionMap(const std::string& section_map)
{
    if (shared_basket_cache)
    {
        shared_basket_cache->SetPhysicalSectionMap(section_map);
    }
}

void SerializedBasketReader::SetCaptureCompressionSections(bool enabled) noexcept
{
    capture_compression_sections = enabled;
    if (shared_basket_cache)
    {
        shared_basket_cache->SetCaptureCompressionSections(enabled);
    }
}

void SerializedBasketReader::Reset() noexcept
{
    EndPagedEntry();
    leaf_reader.Reset();
    const bool uses_root_scratch = plan.Is(SerializedProjectionKind::ROOT_SELECTED_SUBTREE) ||
                                   plan.Is(SerializedProjectionKind::COLLECTION_BRANCH);
    auto* scratch_class = uses_root_scratch ? plan.scratch_class : plan.outer_container_class;
    auto* scratch = owns_outer_collection_scratch ? outer_collection_scratch : nullptr;
    branch = nullptr;
    plan = {};
    layout = {};
    max_entry_bytes = 0;
    max_values_per_entry = 0;
    outer_collection_scratch = nullptr;
    owns_outer_collection_scratch = false;
    shared_basket_cache.reset();
    capture_compression_sections = false;
    resolved_element_version = -1;
    resolved_prefix_element_ids.clear();
    nested_fixed_layout_cache = {};
    cached_action_sequence.reset();
    observed_memberwise_header = 0;
    counters = {};
    try
    {
        if (scratch && scratch_class)
        {
            scratch_class->Destructor(scratch, kFALSE);
        }
    }
    catch (...)
    {
        // DCL57-CPP / ERR59-CPP: never throw across destruction or ROOT ABI.
    }
}

bool SerializedBasketReader::Decode(uint64_t entry, RootNumericBuffer& values,
                                    std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                    bool collect_indices, const SelectionSpanSet* selection)
{
    EndPagedEntry();
    values.clear();
    flat_indices.clear();
    if (plan.Is(SerializedProjectionKind::LEAF_BRANCH))
    {
        const uint8_t* bytes = nullptr;
        size_t entry_size = 0;
        if (!EntrySlice(entry, bytes, entry_size, failure_reason))
        {
            return false;
        }
        const bool decoded = leaf_reader.Decode(bytes, entry_size, plan, layout, max_values_per_entry, values,
                                               flat_indices, failure_reason, collect_indices, selection, counters);
        if (decoded)
        {
            ++counters.entries;
            counters.values += values.size();
        }
        return decoded;
    }
    const uint8_t* bytes = nullptr;
    size_t entry_size = 0;
    if (!EntrySlice(entry, bytes, entry_size, failure_reason))
    {
        RootDebug("SERIALIZED.DECODE_FAILURE",
                  "path=" + plan.logical_path + " entry=" + std::to_string(entry) + " reason=" + failure_reason);
        return false;
    }
    const bool uses_root_actions = plan.Is(SerializedProjectionKind::ROOT_SELECTED_SUBTREE) ||
                                   plan.Is(SerializedProjectionKind::COLLECTION_BRANCH);
    const bool decoded =
        uses_root_actions
            ? DecodeRootProjectionEntry(bytes, entry_size, values, flat_indices, failure_reason, collect_indices,
                                        selection)
        : IsSerializedNestedProjection(plan.Kind())
            ? DecodeNestedProjectionEntry(bytes, entry_size, values, flat_indices, failure_reason, collect_indices,
                                          selection)
            : DecodeFixedProjectionEntry(bytes, entry_size, values, flat_indices, failure_reason, collect_indices,
                                         selection);
    if (!decoded)
    {
        RootDebug("SERIALIZED.DECODE_FAILURE",
                  "path=" + plan.logical_path + " entry=" + std::to_string(entry) + " reason=" + failure_reason);
        return false;
    }
    ++counters.entries;
    counters.values += values.size();
    counters.serialized_bytes += entry_size;
    return true;
}

bool SerializedBasketReader::BeginPagedEntry(uint64_t entry, std::string& reason,
                                             const SelectionSpanSet* selection)
{
    EndPagedEntry();
    if (!plan.Is(SerializedProjectionKind::FIXED_MEMBER))
    {
        reason = "paged serialized decoding requires a fixed-member projection";
        return false;
    }
    const uint8_t* bytes = nullptr;
    size_t entry_size = 0;
    if (!EntrySlice(entry, bytes, entry_size, reason))
    {
        return false;
    }
    size_t payload = 0;
    uint64_t count = 0;
    if (!PrepareFixedProjectionEntry(bytes, entry_size, payload, count, reason) ||
        !page_cursor.Open(bytes, entry_size, payload, count, layout, reason, selection))
    {
        EndPagedEntry();
        return false;
    }
    ++counters.entries;
    counters.serialized_bytes += entry_size;
    return true;
}

bool SerializedBasketReader::ReadPage(size_t rows, RootNumericBuffer& values,
                                      std::vector<int32_t>& indices, std::string& reason, bool collect_indices)
{
    const bool produced = page_cursor.ReadPage(rows, values, indices, reason, collect_indices);
    if (produced)
    {
        counters.values += values.size();
    }
    return produced;
}

bool SerializedBasketReader::HasPage() const noexcept
{
    return page_cursor.HasMore();
}

void SerializedBasketReader::EndPagedEntry() noexcept
{
    page_cursor.Reset();
}

bool SerializedBasketReader::IsBound() const
{
    return branch != nullptr && plan.Supported();
}

const SerializedReadPlan& SerializedBasketReader::Plan() const
{
    return plan;
}

const SerializedReadCounters& SerializedBasketReader::Counters() const
{
    return counters;
}

bool SerializedBasketReader::CurrentBasketInfo(SerializedBasketInfo& info) const
{
    return shared_basket_cache && shared_basket_cache->CurrentBasketInfo(info);
}

bool SerializedBasketReader::EntrySlice(uint64_t entry, const uint8_t*& begin, size_t& size,
                                        std::string& failure_reason)
{
    if (!shared_basket_cache)
    {
        failure_reason = "serialized reader has no physical basket cache";
        return false;
    }
    bool loaded_new_basket = false;
    uint64_t compressed_bytes = 0;
    if (!shared_basket_cache->EntrySlice(entry, max_entry_bytes, begin, size, loaded_new_basket, compressed_bytes,
                                         failure_reason))
    {
        return false;
    }
    if (loaded_new_basket)
    {
        if (shared_basket_cache->LastSliceUsedSection())
        {
            ++counters.section_reads;
        }
        else
        {
            ++counters.baskets;
        }
        counters.compressed_bytes += compressed_bytes;
    }
    return true;
}

bool SerializedBasketReader::DecodeNestedProjectionEntry(const uint8_t* bytes, size_t entry_size,
                                                         RootNumericBuffer& values,
                                                         std::vector<int32_t>& flat_indices,
                                                         std::string& failure_reason, bool collect_indices,
                                                         const SelectionSpanSet* selection)
{
    values.clear();
    flat_indices.clear();
    failure_reason.clear();
    if (!bytes || entry_size < 12)
    {
        failure_reason = "serialized vector entry is shorter than its header";
        return false;
    }
    if (!plan.outer_container_class || !plan.outer_element_class)
    {
        failure_reason = "serialized nested vector plan has no ROOT collection metadata";
        return false;
    }
    if (plan.Is(SerializedProjectionKind::SELECTED_SUBTREE) &&
        (!outer_collection_scratch || plan.projection_levels.empty() || !plan.index_depth))
    {
        failure_reason = "serialized selected-subtree projection has no safe traversal metadata";
        return false;
    }
    if (entry_size > static_cast<size_t>(std::numeric_limits<Int_t>::max()))
    {
        failure_reason = "serialized nested vector entry exceeds ROOT buffer limits";
        return false;
    }
    serialized_codec::CheckedByteCursor header(bytes, entry_size);
    uint32_t raw_byte_count = 0;
    uint32_t memberwise_header = 0;
    if (!header.ReadBE32(raw_byte_count) || !header.ReadBE32(memberwise_header))
    {
        failure_reason = "serialized vector entry is shorter than its ROOT header";
        return false;
    }
    if ((raw_byte_count & serialized_codec::ROOT_BYTE_COUNT_MASK) == 0)
    {
        failure_reason = "serialized vector entry has no ROOT byte-count marker";
        return false;
    }
    const uint64_t declared_size =
        static_cast<uint64_t>(raw_byte_count & serialized_codec::ROOT_BYTE_COUNT_VALUE_MASK) + 4;
    if (declared_size != entry_size)
    {
        failure_reason = "serialized vector byte-count does not match entry offsets";
        return false;
    }
    if (!memberwise_header)
    {
        failure_reason = "serialized vector has an empty member-wise header";
        return false;
    }
    if (!observed_memberwise_header)
    {
        observed_memberwise_header = memberwise_header;
    }
    if (memberwise_header != observed_memberwise_header)
    {
        failure_reason = "member-wise streamer header changed inside one physical branch";
        return false;
    }
    try
    {
        TBufferFile buffer(TBuffer::kRead, static_cast<Int_t>(entry_size), const_cast<uint8_t*>(bytes), kFALSE);
        if (branch && branch->GetTree() && branch->GetTree()->GetCurrentFile())
        {
            buffer.SetParent(branch->GetTree()->GetCurrentFile());
        }
        UInt_t start = 0;
        UInt_t byte_count = 0;
        const Version_t collection_version = buffer.ReadVersion(&start, &byte_count, plan.outer_container_class);
        if ((collection_version & TBufferFile::kStreamedMemberWise) == 0)
        {
            failure_reason = "serialized outer vector is not member-wise streamed";
            return false;
        }
        if (static_cast<uint64_t>(start) + byte_count + 4 != entry_size)
        {
            failure_reason = "ROOT member-wise byte-count differs from basket entry offsets";
            return false;
        }
        const Version_t element_version = buffer.ReadVersionForMemberWise(plan.outer_element_class);
        if (resolved_element_version != element_version)
        {
            cached_action_sequence.reset();
        }
        if (!ResolveSerializedNestedVersion(plan, element_version, resolved_element_version,
                                            resolved_prefix_element_ids, failure_reason))
        {
            return false;
        }
        Int_t signed_outer_count = -1;
        buffer.ReadInt(signed_outer_count);
        if (signed_outer_count < 0 || static_cast<uint64_t>(signed_outer_count) > max_values_per_entry)
        {
            failure_reason = "serialized outer vector count exceeds configured safety limit";
            return false;
        }
        const uint64_t outer_count = static_cast<uint32_t>(signed_outer_count);
        if (!outer_count)
        {
            if (static_cast<size_t>(buffer.Length()) != entry_size)
            {
                failure_reason = "empty serialized outer vector has unexpected member payload";
                return false;
            }
            return true;
        }
        const Int_t nested_column_start = buffer.Length();
        if (!ConsumeSerializedSelectedMembers(buffer, plan, element_version, outer_count, outer_collection_scratch,
                                              resolved_prefix_element_ids, cached_action_sequence, failure_reason))
        {
            return false;
        }
        if (plan.Is(SerializedProjectionKind::SELECTED_SUBTREE))
        {
            return CollectSerializedSelectedSubtree(plan, outer_collection_scratch, max_values_per_entry, values,
                                                    flat_indices, failure_reason, collect_indices, selection);
        }
        if (plan.Is(SerializedProjectionKind::NESTED_FIXED_MEMBER))
        {
            if (DecodeSerializedNestedFixedColumn(buffer, plan, entry_size, outer_count, max_values_per_entry,
                                                  layout.primitive_kind, nested_fixed_layout_cache, values,
                                                  flat_indices, failure_reason,
                                                  collect_indices, selection))
            {
                if (counters.entries == 0)
                {
                    RootDebug("SERIALIZED.NESTED_FIXED_OFFSET", "path=" + plan.logical_path);
                }
                ++counters.nested_fixed_direct_entries;
                return true;
            }
            const auto offset_reason = failure_reason;
            if (selection)
            {
                return false;
            }
            RootDebug("SERIALIZED.NESTED_FIXED_FALLBACK", "path=" + plan.logical_path + " reason=" + offset_reason);
            buffer.SetBufferOffset(nested_column_start);
            cached_action_sequence.reset();
            SerializedReadPlan selected_plan = plan;
            selected_plan.Select(SerializedProjectionKind::SELECTED_SUBTREE);
            if (!ConsumeSerializedSelectedMembers(buffer, selected_plan, element_version, outer_count,
                                                  outer_collection_scratch, resolved_prefix_element_ids,
                                                  cached_action_sequence, failure_reason))
            {
                failure_reason = offset_reason + "; selected subtree fallback failed: " + failure_reason;
                cached_action_sequence.reset();
                return false;
            }
            cached_action_sequence.reset();
            const bool collected =
                CollectSerializedSelectedSubtree(selected_plan, outer_collection_scratch, max_values_per_entry, values,
                                                 flat_indices, failure_reason, collect_indices, selection);
            if (collected)
            {
                ++counters.nested_fixed_scratch_entries;
            }
            return collected;
        }
        const Int_t root_offset = buffer.Length();
        if (root_offset < 0 || static_cast<size_t>(root_offset) > entry_size)
        {
            failure_reason = "ROOT serialized prefix actions moved outside the basket entry";
            return false;
        }
        const size_t column_offset = static_cast<size_t>(root_offset);
        return DecodeSerializedNestedPrimitiveVectorColumn(bytes, entry_size, column_offset, outer_count, layout,
                                                           max_values_per_entry, values, flat_indices, failure_reason,
                                                           collect_indices, selection);
    }
    catch (const std::exception& ex)
    {
        failure_reason = std::string("ROOT failed while consuming serialized member prefix: ") + ex.what();
        return false;
    }
    catch (...)
    {
        failure_reason = "ROOT failed while consuming serialized member prefix";
        return false;
    }
}

bool SerializedBasketReader::DecodeRootProjectionEntry(const uint8_t* bytes, size_t entry_size,
                                                       RootNumericBuffer& values,
                                                       std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                                       bool collect_indices, const SelectionSpanSet* selection)
{
    values.clear();
    flat_indices.clear();
    if (!bytes || !entry_size || !plan.scratch_class || !outer_collection_scratch || plan.root_action_ids.empty() ||
        plan.projection_levels.empty())
    {
        failure_reason = "serialized root-class projection has no safe action metadata";
        return false;
    }
    if (entry_size > static_cast<size_t>(std::numeric_limits<Int_t>::max()))
    {
        failure_reason = "serialized root-class entry exceeds ROOT buffer limits";
        return false;
    }
    try
    {
        TBufferFile buffer(TBuffer::kRead, static_cast<Int_t>(entry_size), const_cast<uint8_t*>(bytes), kFALSE);
        if (branch && branch->GetTree() && branch->GetTree()->GetCurrentFile())
        {
            buffer.SetParent(branch->GetTree()->GetCurrentFile());
        }
        // Apply the on-file action sequence at byte zero without an outer version frame.
        auto* branch_element = dynamic_cast<TBranchElement*>(branch);
        auto* streamer = branch_element ? branch_element->GetInfo() : nullptr;
        if (!streamer)
        {
            failure_reason = "ROOT branch has no on-file streamer info for root-class actions";
            return false;
        }
        auto* elements = streamer->GetElements();
        const int selected_id = plan.root_action_ids.empty() ? -1 : plan.root_action_ids.back();
        auto* selected_element = elements && selected_id >= 0 && selected_id < elements->GetEntries()
                                     ? dynamic_cast<TStreamerElement*>(elements->At(selected_id))
                                     : nullptr;
        if (!selected_element || plan.projected_member_name != selected_element->GetName())
        {
            failure_reason = "serialized root-class selected action changed in the on-file schema";
            return false;
        }
        // Use non-collection member-wise actions, matching ROOT branch types 0..2.
        if (!cached_action_sequence)
        {
            auto* all_actions = streamer->GetReadMemberWiseActions(kFALSE);
            if (!all_actions)
            {
                failure_reason = "ROOT has no member-wise actions for serialized root-class projection";
                return false;
            }
            cached_action_sequence.reset(all_actions->CreateSubSequence(plan.root_action_ids, 0));
            if (!cached_action_sequence)
            {
                failure_reason = "ROOT could not build root-class selected action sequence";
                return false;
            }
        }
        buffer.ApplySequence(*cached_action_sequence, outer_collection_scratch);
        const Int_t consumed = buffer.Length();
        if (consumed < 0 || static_cast<size_t>(consumed) > entry_size)
        {
            failure_reason = "ROOT root-class selected actions moved outside the basket entry";
            return false;
        }
        return CollectSerializedSelectedSubtree(plan, outer_collection_scratch, max_values_per_entry, values,
                                                flat_indices, failure_reason, collect_indices, selection);
    }
    catch (const std::exception& ex)
    {
        failure_reason = std::string("ROOT failed while consuming root-class selected actions: ") + ex.what();
        return false;
    }
    catch (...)
    {
        failure_reason = "ROOT failed while consuming root-class selected actions";
        return false;
    }
}

bool SerializedBasketReader::PrepareFixedProjectionEntry(const uint8_t* bytes, size_t entry_size,
                                                         size_t& payload_offset, uint64_t& count,
                                                         std::string& failure_reason)
{
    if (!bytes || !entry_size || !plan.outer_container_class || !plan.outer_element_class)
    {
        failure_reason = "serialized fixed projection has no ROOT collection metadata";
        return false;
    }
    if (entry_size > static_cast<size_t>(std::numeric_limits<Int_t>::max()))
    {
        failure_reason = "serialized fixed projection exceeds ROOT buffer limits";
        return false;
    }
    try
    {
        TBufferFile buffer(TBuffer::kRead, static_cast<Int_t>(entry_size), const_cast<uint8_t*>(bytes), kFALSE);
        if (branch && branch->GetTree() && branch->GetTree()->GetCurrentFile())
        {
            buffer.SetParent(branch->GetTree()->GetCurrentFile());
        }
        UInt_t start = 0;
        UInt_t byte_count = 0;
        const Version_t collection_version = buffer.ReadVersion(&start, &byte_count, plan.outer_container_class);
        if ((collection_version & TBufferFile::kStreamedMemberWise) == 0)
        {
            failure_reason = "serialized fixed projection is not member-wise streamed";
            return false;
        }
        if (static_cast<uint64_t>(start) + byte_count + 4 != entry_size)
        {
            failure_reason = "ROOT fixed-projection byte-count differs from basket entry offsets";
            return false;
        }
        const Version_t element_version = buffer.ReadVersionForMemberWise(plan.outer_element_class);
        if (element_version < 0)
        {
            failure_reason = "serialized fixed projection has an invalid element version";
            return false;
        }
        if (resolved_element_version != element_version)
        {
            SerializedEntryLayout resolved_layout;
            if (!ResolveSerializedFixedLayout(plan, element_version, resolved_layout, failure_reason))
            {
                return false;
            }
            layout = std::move(resolved_layout);
            resolved_element_version = element_version;
        }
        Int_t signed_count = -1;
        buffer.ReadInt(signed_count);
        if (signed_count < 0)
        {
            failure_reason = "serialized fixed projection has a negative collection count";
            return false;
        }
        const Int_t payload_cursor = buffer.Length();
        if (payload_cursor < 0 || static_cast<size_t>(payload_cursor) > entry_size)
        {
            failure_reason = "ROOT fixed-projection header moved outside the basket entry";
            return false;
        }
        payload_offset = static_cast<size_t>(payload_cursor);
        count = static_cast<uint32_t>(signed_count);
        return true;
    }
    catch (const std::exception& ex)
    {
        failure_reason = std::string("ROOT failed while parsing the fixed-projection header: ") + ex.what();
        return false;
    }
    catch (...)
    {
        failure_reason = "ROOT failed while parsing the fixed-projection header";
        return false;
    }
}

bool SerializedBasketReader::DecodeFixedProjectionEntry(const uint8_t* bytes, size_t entry_size,
                                                        RootNumericBuffer& values,
                                                        std::vector<int32_t>& flat_indices, std::string& reason,
                                                        bool collect_indices, const SelectionSpanSet* selection)
{
    size_t payload = 0;
    uint64_t count = 0;
    if (!PrepareFixedProjectionEntry(bytes, entry_size, payload, count, reason))
    {
        return false;
    }
    return DecodeSerializedVectorPayload(bytes, entry_size, payload, count, layout, max_values_per_entry, values,
                                         flat_indices, reason, collect_indices, selection);
}

} // namespace duckdb::rootlake
