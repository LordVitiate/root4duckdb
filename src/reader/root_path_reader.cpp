#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/reader/root_path_reader.hpp"

#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/core/root_file_opener.hpp"
#include "root4duckdb/reader/root_branch_projection.hpp"
#include "root4duckdb/reader/root_offset_cursor.hpp"
#include "root4duckdb/reader/root_offset_types.hpp"
#include "root4duckdb/reader/root_offset_value_reader.hpp"
#include "root4duckdb/reader/root_read_result.hpp"

#include "duckdb/common/exception.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>

namespace duckdb::rootlake
{

struct RootPathReader::ObjectCursorState
{
    explicit ObjectCursorState(const std::vector<PathLevel>& resolved_levels) : stable_levels(resolved_levels)
    {
    }

    std::vector<PathLevel> stable_levels;
    OffsetValueCursor cursor;
    // Preserve the object decoder's page buffers across event/page boundaries.
    ReadResult numeric_page;
};

RootPathReader::RootPathReader() = default;
RootPathReader::~RootPathReader() = default;
RootPathReader::RootPathReader(RootPathReader&&) noexcept = default;
RootPathReader& RootPathReader::operator=(RootPathReader&&) noexcept = default;

namespace
{

std::string PrimitiveText(const RootPrimitiveValue& value)
{
    switch (value.kind)
    {
    case RootPrimitiveKind::SIGNED:
        return std::to_string(value.signed_value);
    case RootPrimitiveKind::UNSIGNED:
        return std::to_string(value.unsigned_value);
    case RootPrimitiveKind::FLOATING:
    {
        std::ostringstream stream;
        stream << std::setprecision(17) << value.floating_value;
        return stream.str();
    }
    }
    return "unknown";
}

template <class VALUE, class FORMAT>
std::string ValidationMismatch(const std::vector<VALUE>& decoded, const std::vector<int32_t>& decoded_indices,
                               const std::vector<VALUE>& reference, const std::vector<int32_t>& reference_indices,
                               FORMAT&& format)
{
    std::string reason = "serialized values differ from universal ROOT reader"
                         " (decoded_values=" +
                         std::to_string(decoded.size()) + ", reference_values=" + std::to_string(reference.size()) +
                         ", decoded_indices=" + std::to_string(decoded_indices.size()) +
                         ", reference_indices=" + std::to_string(reference_indices.size());
    const auto value_count = std::min(decoded.size(), reference.size());
    for (size_t i = 0; i < value_count; ++i)
    {
        if (decoded[i] != reference[i] && !(std::isnan(decoded[i]) && std::isnan(reference[i])))
        {
            reason += ", first_value=" + std::to_string(i) + ", decoded=" + format(decoded[i]) +
                      ", reference=" + format(reference[i]);
            break;
        }
    }
    const auto index_count = std::min(decoded_indices.size(), reference_indices.size());
    for (size_t i = 0; i < index_count; ++i)
    {
        if (decoded_indices[i] != reference_indices[i])
        {
            reason += ", first_index=" + std::to_string(i) + ", decoded_index=" + std::to_string(decoded_indices[i]) +
                      ", reference_index=" + std::to_string(reference_indices[i]);
            break;
        }
    }
    reason += ')';
    return reason;
}

bool PrimitiveEqual(const RootPrimitiveValue& left, const RootPrimitiveValue& right)
{
    if (left.kind != right.kind)
    {
        return false;
    }
    switch (left.kind)
    {
    case RootPrimitiveKind::SIGNED:
        return left.signed_value == right.signed_value;
    case RootPrimitiveKind::UNSIGNED:
        return left.unsigned_value == right.unsigned_value;
    case RootPrimitiveKind::FLOATING:
        return left.floating_value == right.floating_value ||
               (std::isnan(left.floating_value) && std::isnan(right.floating_value));
    }
    return false;
}

} // namespace

void RootPathReader::Resolve(const ResolvedRootPath& resolved)
{
    Reset();
    tree = resolved.tree;
    path = resolved.path;
    levels = resolved.levels;
    index_depth = rootlake::IndexDepth(levels);
    physical_branch = resolved.physical_branch;
    physical_mode = resolved.physical_mode;
    object_fallback_available = resolved.root_class != nullptr;
    serialized_plan = BuildSerializedReadPlan(resolved.root_class, path, physical_branch, levels);
}

void RootPathReader::BindObjectPath(std::vector<PathLevel> levels_p)
{
    Reset();
    if (levels_p.empty())
    {
        throw InvalidInputException("ROOT object-only path must contain at least one level");
    }
    levels = std::move(levels_p);
    index_depth = rootlake::IndexDepth(levels);
}

RootPathReaderStartResult RootPathReader::StartSerialized(RootPathReaderOptions options_p, std::string rejection_reason)
{
    options_p.Validate();
    options = std::move(options_p);
    validation_remaining = options.validation_entries;
    if (!object_fallback_available && validation_remaining != 0)
    {
        throw InvalidInputException("raw_validation_entries requires a ROOT class dictionary for " +
                                    serialized_plan.logical_path);
    }
    serialized_active = false;
    fallback_recorded = false;
    if (options.reader_mode == RootReaderMode::OBJECT && object_fallback_available)
    {
        return {RootPathStartRoute::OBJECT_ONLY};
    }
    if (rejection_reason.empty() && !serialized_plan.Supported())
    {
        rejection_reason = serialized_plan.RejectionReason().empty() ? "serialized reader is unavailable"
                                                                     : serialized_plan.RejectionReason();
    }
    if (!rejection_reason.empty())
    {
        const bool activated = ActivateFallback(rejection_reason);
        return {activated ? RootPathStartRoute::OBJECT_FALLBACK : RootPathStartRoute::OBJECT_ONLY};
    }
    if (validation_remaining > 0 && !BindIsolatedValidationReader(rejection_reason))
    {
        const bool activated = ActivateFallback(rejection_reason);
        return {activated ? RootPathStartRoute::OBJECT_FALLBACK : RootPathStartRoute::OBJECT_ONLY};
    }
    serialized_reader.Bind(physical_branch, serialized_plan, options.max_entry_bytes, options.max_values_per_entry,
                           serialized_basket_cache);
    serialized_reader.SetCaptureCompressionSections(options.capture_compression_sections);
    serialized_active = true;
    return {RootPathStartRoute::SERIALIZED};
}

void RootPathReader::SetSerializedBasketCache(std::shared_ptr<SerializedBasketCache> cache)
{
    serialized_basket_cache = std::move(cache);
}

void RootPathReader::SetPhysicalSectionMap(const std::string& section_map)
{
    serialized_reader.SetPhysicalSectionMap(section_map);
}

void RootPathReader::AttachSharedBasketCache(
    std::unordered_map<TBranch*, std::shared_ptr<SerializedBasketCache>>& caches, RootAtomicTimingStage* load_timing)
{
    if (!physical_branch)
    {
        return;
    }
    auto& cache = caches[physical_branch];
    if (!cache)
    {
        cache = std::make_shared<SerializedBasketCache>();
        cache->Bind(physical_branch);
        cache->SetLoadTiming(load_timing);
    }
    SetSerializedBasketCache(cache);
}

void RootPathReader::BeginObjectEntry(void* object, int64_t entry_id)
{
    if (!object || levels.empty())
    {
        throw InvalidInputException("Cannot start ROOT object cursor without an object and resolved path");
    }
    if (!object_cursor_state)
    {
        object_cursor_state = std::make_unique<ObjectCursorState>(levels);
    }
    object_cursor_state->cursor.Open(object, object_cursor_state->stable_levels, entry_id);
}

bool RootPathReader::ReadObjectPage(idx_t maximum_rows, ReadResult& result)
{
    if (!object_cursor_state)
    {
        result.Clear();
        return false;
    }
    return object_cursor_state->cursor.ReadPage(maximum_rows, result);
}

bool RootPathReader::HasObjectPage() const noexcept
{
    return object_cursor_state && object_cursor_state->cursor.HasMore();
}

void RootPathReader::EndObjectEntry() noexcept
{
    if (object_cursor_state)
    {
        object_cursor_state->cursor.Reset();
    }
}

RootPathReadResult RootPathReader::TryReadSerialized(uint64_t entry, RootEntryReader* object_entry,
                                                     RootNumericBuffer& values,
                                                     std::vector<int32_t>& flat_indices, bool collect_indices,
                                                     const SelectionSpanSet* selection)
{
    values.clear();
    if (!serialized_active)
    {
        if (selection)
        {
            throw IOException("selected serialized ROOT decoding is unavailable for " + serialized_plan.logical_path);
        }
        return {RootPathReadRoute::NOT_ATTEMPTED, false};
    }
    RootNumericBuffer reference_values;
    std::vector<int32_t> reference_indices;
    void* reference_object = nullptr;
    if (validation_remaining > 0)
    {
        // Keep the oracle independent from branch-local addresses and cursors.
        if (!object_entry)
        {
            throw InternalException("ROOT serialized validation has no object reader");
        }
        reference_object = object_entry->ReadFrom(validation_reader);
        if (reference_object)
        {
            CollectTypedFlat(reference_object, reference_values, reference_indices, selection);
        }
    }
    std::string failure_reason;
    const bool decoded = serialized_reader.Decode(entry, values, flat_indices, failure_reason,
                                                  collect_indices || validation_remaining > 0, selection);
    if (!decoded)
    {
        if (selection)
        {
            throw IOException("selected serialized ROOT decoding failed for " + serialized_plan.logical_path +
                              ": " + failure_reason);
        }
        const bool activated = ActivateFallback(failure_reason);
        return {activated ? RootPathReadRoute::OBJECT_FALLBACK : RootPathReadRoute::NOT_ATTEMPTED, false};
    }
    if (validation_remaining > 0)
    {
        if (!reference_object || !EqualDecodedValues(values, flat_indices, reference_values, reference_indices))
        {
            std::string reason = "serialized values differ from universal ROOT reader"
                                 " (decoded_values=" +
                                 std::to_string(values.size()) +
                                 ", reference_values=" + std::to_string(reference_values.size()) +
                                 ", decoded_indices=" + std::to_string(flat_indices.size()) +
                                 ", reference_indices=" + std::to_string(reference_indices.size());
            const auto value_count = std::min(values.size(), reference_values.size());
            for (size_t i = 0; i < value_count; ++i)
            {
                if (!PrimitiveEqual(values[i], reference_values[i]))
                {
                    reason += ", first_value=" + std::to_string(i) + ", decoded=" + PrimitiveText(values[i]) +
                              ", reference=" + PrimitiveText(reference_values[i]);
                    break;
                }
            }
            const auto index_count = std::min(flat_indices.size(), reference_indices.size());
            for (size_t i = 0; i < index_count; ++i)
            {
                if (flat_indices[i] != reference_indices[i])
                {
                    reason += ", first_index=" + std::to_string(i) +
                              ", decoded_index=" + std::to_string(flat_indices[i]) +
                              ", reference_index=" + std::to_string(reference_indices[i]);
                    break;
                }
            }
            reason += ')';
            if (selection)
            {
                throw IOException("selected serialized ROOT validation failed for " + serialized_plan.logical_path +
                                  ": " + reason);
            }
            const bool activated = ActivateFallback(reason);
            return {activated ? RootPathReadRoute::OBJECT_FALLBACK : RootPathReadRoute::NOT_ATTEMPTED, true};
        }
        --validation_remaining;
    }
    return {RootPathReadRoute::SERIALIZED, true};
}

RootNumericEntryStartResult RootPathReader::BeginNumericEntry(uint64_t entry, RootEntryReader* object_entry,
                                                              int64_t entry_id, RootNumericBuffer& values,
                                                              std::vector<int32_t>& flat_indices,
                                                              RootNumericReadOptions read_options)
{
    if (HasNumericPage())
    {
        throw IOException("cannot begin another ROOT entry with unread numeric pages");
    }
    EndNumericPage();
    values.clear();
    flat_indices.clear();
    bool fallback_activated = false;
    if (serialized_active && serialized_plan.Is(SerializedProjectionKind::FIXED_MEMBER) && validation_remaining == 0)
    {
        const auto paged = BeginSerializedPage(entry, read_options.selection);
        fallback_activated = paged.FallbackActivated();
        if (paged.Serialized())
        {
            return {RootNumericEntryRoute::SERIALIZED_PAGE, false, fallback_activated};
        }
    }
    bool attempt_decoded = false;
    if (serialized_active)
    {
        const auto read = TryReadSerialized(entry, object_entry, values, flat_indices,
                                            read_options.include_indices, read_options.selection);
        fallback_activated = fallback_activated || read.FallbackActivated();
        attempt_decoded = read.Decoded();
        if (read.Serialized())
        {
            return {RootNumericEntryRoute::SERIALIZED_VALUES, attempt_decoded, fallback_activated};
        }
        if (read.FallbackActivated() && object_entry && object_entry->LoadCount() != 0)
        {
            object_entry->Invalidate();
        }
    }
    if (read_options.selection)
    {
        throw IOException("selected serialized ROOT reader is unavailable for " + serialized_plan.logical_path);
    }
    if (!object_entry || !object_fallback_available)
    {
        throw IOException("ROOT physical primitive path has no safe object fallback: " + serialized_plan.logical_path);
    }
    void* object = object_entry->Read();
    if (!object)
    {
        return {RootNumericEntryRoute::NONE, attempt_decoded, fallback_activated};
    }
    BeginObjectEntry(object, entry_id);
    return {RootNumericEntryRoute::OBJECT_PAGE, attempt_decoded, fallback_activated};
}

RootNumericPageSource RootPathReader::ReadNumericPage(idx_t rows, RootNumericBuffer& values,
                                                      std::vector<int32_t>& flat_indices,
                                                      RootNumericReadOptions read_options)
{
    values.clear();
    flat_indices.clear();
    if (rows == 0)
    {
        throw InvalidInputException("ROOT numeric page size must be positive");
    }
    if (serialized_reader.HasPage())
    {
        std::string reason;
        if (!serialized_reader.ReadPage(rows, values, flat_indices, reason, read_options.include_indices))
        {
            if (!reason.empty())
            {
                // Once a page escapes, switching to object decoding could duplicate values.
                throw IOException("ROOT serialized cursor failed: " + reason);
            }
            return RootNumericPageSource::NONE;
        }
        return RootNumericPageSource::SERIALIZED;
    }
    if (!HasObjectPage())
    {
        return RootNumericPageSource::NONE;
    }
    auto& page = object_cursor_state->numeric_page;
    if (!ReadObjectPage(rows, page))
    {
        return RootNumericPageSource::NONE;
    }
    if (!page.is_string_flag.empty() || !page.HasIndexShape(index_depth))
    {
        throw IOException("ROOT numeric page has an invalid value or index shape");
    }
    if (read_options.include_indices)
    {
        flat_indices.swap(page.flat_indices);
    }
    // Return the decoded page without copying; keep the previous output buffer
    // in this worker's scratch page for reuse on the next object read.
    values.swap(page.numbers);
    return RootNumericPageSource::OBJECT;
}

bool RootPathReader::HasNumericPage() const noexcept
{
    return serialized_reader.HasPage() || HasObjectPage();
}

void RootPathReader::EndNumericPage() noexcept
{
    serialized_reader.EndPagedEntry();
    EndObjectEntry();
}

void RootPathReader::Reset()
{
    // Non-owning cursor references must die before the owning ROOT context.
    object_cursor_state.reset();
    EndNumericPage();
    serialized_reader.Reset();
    serialized_basket_cache.reset();
    validation_reader.Reset();
    validation_file.reset();
    tree = nullptr;
    path = {};
    levels.clear();
    physical_branch = nullptr;
    physical_mode.clear();
    index_depth = 0;
    options = {};
    serialized_plan = {};
    serialized_active = false;
    object_fallback_available = false;
    fallback_recorded = false;
    validation_remaining = 0;
}

bool RootPathReader::SerializedActive() const
{
    return serialized_active;
}

uint32_t RootPathReader::ValidationRemaining() const
{
    return validation_remaining;
}

idx_t RootPathReader::IndexDepth() const
{
    return index_depth;
}

const ParsedPath& RootPathReader::Path() const
{
    return path;
}

const std::vector<PathLevel>& RootPathReader::Levels() const
{
    return levels;
}

TBranch* RootPathReader::PhysicalBranch() const
{
    return physical_branch;
}

const std::string& RootPathReader::PhysicalMode() const
{
    return physical_mode;
}

const SerializedReadPlan& RootPathReader::SerializedPlan() const
{
    return serialized_plan;
}

const SerializedReadCounters& RootPathReader::SerializedCounters() const
{
    return serialized_reader.Counters();
}

bool RootPathReader::CurrentBasketInfo(SerializedBasketInfo& info) const
{
    return serialized_reader.CurrentBasketInfo(info);
}

void RootPathReader::CollectTypedFlat(void* object, RootNumericBuffer& values,
                                      std::vector<int32_t>& flat_indices, const SelectionSpanSet* selection) const
{
    values.clear();
    flat_indices.clear();
    OffsetValueReader::CollectTypedFlat(object, levels, index_depth, -1, values, flat_indices, selection);
}

bool RootPathReader::BindIsolatedValidationReader(std::string& failure_reason)
{
    auto* source_file = tree ? tree->GetCurrentFile() : nullptr;
    const std::string source_name = source_file && source_file->GetName() ? source_file->GetName() : "";
    const std::string tree_name = tree && tree->GetName() ? tree->GetName() : "";
    if (source_name.empty() || tree_name.empty() || path.root_class.empty())
    {
        failure_reason = "serialized validation cannot resolve the source ROOT file, tree or class";
        return false;
    }
    try
    {
        auto opened = OpenRootFile(source_name);
        validation_file = std::move(opened.file);
        if (!validation_file || validation_file->IsZombie())
        {
            validation_file.reset();
            failure_reason = "serialized validation cannot open an isolated ROOT file context: " + opened.error;
            return false;
        }
        validation_reader.Bind(*validation_file, tree_name, path.root_class, options.dictionary_cleanup_mode);
        if (validation_reader.Tree() == tree)
        {
            validation_reader.Reset();
            validation_file.reset();
            failure_reason = "serialized validation ROOT context is not isolated from the projected tree";
            return false;
        }
        EnableAllBranches(validation_reader.Tree(), options.tree_cache_bytes);
        RootDebug("SERIALIZED.VALIDATION_ISOLATED",
                  "path=" + serialized_plan.logical_path + " file=" + source_name + " tree=" + tree_name);
        return true;
    }
    catch (const std::exception& exception)
    {
        validation_reader.Reset();
        validation_file.reset();
        failure_reason =
            std::string("serialized validation cannot create an isolated ROOT context: ") + exception.what();
        return false;
    }
}

bool RootPathReader::ActivateFallback(const std::string& reason)
{
    if (!object_fallback_available || options.reader_mode == RootReaderMode::SERIALIZED)
    {
        throw IOException("serialized reader cannot " + options.operation + " " + serialized_plan.logical_path +
                          ": " + reason);
    }
    serialized_active = false;
    serialized_reader.ReleaseBindings();
    if (options.enable_all_branches_on_fallback && tree)
    {
        EnableAllBranches(tree, options.tree_cache_bytes);
    }
    if (fallback_recorded)
    {
        return false;
    }
    fallback_recorded = true;
    WarnRootFallbackOnce(serialized_plan.logical_path, serialized_plan.schema_fingerprint, reason);
    return true;
}

RootPathReadResult RootPathReader::BeginSerializedPage(uint64_t entry, const SelectionSpanSet* selection)
{
    if (!serialized_active || validation_remaining != 0 || !serialized_plan.Is(SerializedProjectionKind::FIXED_MEMBER))
    {
        return {RootPathReadRoute::NOT_ATTEMPTED, false};
    }
    std::string reason;
    if (!serialized_reader.BeginPagedEntry(entry, reason, selection))
    {
        if (selection)
        {
            throw IOException("selected serialized ROOT page failed for " + serialized_plan.logical_path +
                              ": " + reason);
        }
        const bool activated = ActivateFallback(reason);
        return {activated ? RootPathReadRoute::OBJECT_FALLBACK : RootPathReadRoute::NOT_ATTEMPTED, false};
    }
    return {RootPathReadRoute::SERIALIZED, true};
}

} // namespace duckdb::rootlake
