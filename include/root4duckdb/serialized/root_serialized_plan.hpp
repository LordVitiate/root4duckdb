#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_PLAN_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_PLAN_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"
#include "root4duckdb/serialized/root_serialized_codec.hpp"
#include "root4duckdb/serialized/root_selection_span_set.hpp"
#include "duckdb/common/common.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

class TBranch;
class TClass;
class TBufferFile;
class TLeaf;
namespace TStreamerInfoActions
{
class TActionSequence;
}

namespace duckdb::rootlake
{

/// Supported serialized projection shapes.
enum class SerializedProjectionKind : uint8_t
{
    FIXED_MEMBER = 0,
    NESTED_PRIMITIVE_VECTOR = 1,
    // Materialize the first selected subtree, then traverse the remaining semantic path.
    SELECTED_SUBTREE = 2,
    /// A self-contained primitive split branch read without a root object.
    LEAF_BRANCH = 3,
    /// Member-wise actions over an unsplit top-level branch or one standalone inline-object member branch.
    ROOT_SELECTED_SUBTREE = 4,
    /// One self-contained split STL member decoded into a private root scratch object.
    COLLECTION_BRANCH = 5,
    // Checked byte-offset decoder for nested vector<object>/vector<object>/fixed primitive.
    NESTED_FIXED_MEMBER = 6
};

/// Parses and formats reader and projection modes.
/// @{
bool IsSerializedNestedProjection(SerializedProjectionKind kind);
const char* SerializedProjectionName(SerializedProjectionKind kind);
/// @}

struct SerializedPlanRejected
{
    std::string reason;
};
struct SerializedFixedProjection
{
};
struct SerializedNestedPrimitiveProjection
{
};
struct SerializedSelectedSubtreeProjection
{
};
struct SerializedLeafBranchProjection
{
    bool framed_vector = false;
};
struct SerializedRootSubtreeProjection
{
};
struct SerializedCollectionBranchProjection
{
};
struct SerializedNestedFixedProjection
{
};

using SerializedProjectionState =
    std::variant<SerializedPlanRejected, SerializedFixedProjection, SerializedNestedPrimitiveProjection,
                 SerializedSelectedSubtreeProjection, SerializedLeafBranchProjection, SerializedRootSubtreeProjection,
                 SerializedCollectionBranchProjection, SerializedNestedFixedProjection>;

/// Conservative plan for decoding one physical basket projection.
struct SerializedReadPlan
{
    SerializedProjectionState projection;
    std::string logical_path;
    std::string root_class;
    std::string container_name;
    std::string element_class;
    std::string projected_member_name;
    std::string value_type;
    std::string physical_branch_name;
    std::string schema_fingerprint;
    // Loaded dictionaries own these pointers; ROOT resolves variable-width prefixes.
    TClass* outer_container_class = nullptr;
    TClass* outer_element_class = nullptr;
    TClass* nested_container_class = nullptr;
    TClass* nested_element_class = nullptr;
    std::string nested_member_name;
    TClass* scratch_class = nullptr;
    std::vector<int> prefix_element_ids;
    std::vector<int> root_action_ids;
    // Needed when ROOT materializes one selected member directly from the
    // basket before the offset walker projects an arbitrary-depth child.
    std::vector<PathLevel> projection_levels;
    uint32_t streamer_version = 0;
    uint32_t bytes_before_value_per_element = 0;
    uint32_t value_bytes = 0;
    uint64_t fixed_array_length = 1;
    std::vector<uint32_t> array_dimensions;
    idx_t index_depth = 0;

    [[nodiscard]] bool Supported() const noexcept;
    [[nodiscard]] bool Is(SerializedProjectionKind kind) const noexcept;
    [[nodiscard]] SerializedProjectionKind Kind() const;
    [[nodiscard]] const std::string& RejectionReason() const noexcept;
    void Select(SerializedProjectionKind kind);
    void Reject(std::string reason);
};

/// Builds a conservative plan; unsupported layouts use object fallback.
SerializedReadPlan BuildSerializedReadPlan(TClass* root_class, const ParsedPath& path, TBranch* physical_branch,
                                           const std::vector<PathLevel>& levels);

/// Configures nested serialized projections from streamer metadata.
bool ConfigureSerializedDeepProjection(const ParsedPath& path, const std::vector<PathLevel>& levels,
                                       TClass* outer_element_class, SerializedReadPlan& plan,
                                       std::string& failure_reason);

/// Resolves a versioned member action sequence.
bool ResolveSerializedVersionedMember(const SerializedReadPlan& plan, int32_t element_version,
                                      std::vector<int>& prefix_element_ids, std::string& failure_reason);

/// Resolves a nested collection version and its prefix actions.
bool ResolveSerializedNestedVersion(const SerializedReadPlan& plan, int32_t element_version,
                                    int32_t& resolved_element_version, std::vector<int>& prefix_element_ids,
                                    std::string& failure_reason);

/// Rebuilds a fixed primitive projection from the on-file element version.
bool ResolveSerializedFixedLayout(const SerializedReadPlan& plan, int32_t element_version,
                                  SerializedEntryLayout& resolved_layout, std::string& failure_reason);

/// Calculates the versioned offset of a nested fixed member using the fixed-member validator.
bool ResolveSerializedNestedFixedLayout(const SerializedReadPlan& plan, int32_t element_version,
                                        SerializedEntryLayout& resolved_layout, std::string& failure_reason);

// Validates the complete versioned member-wise element layout so that the
// decoder can advance between nested vectors without materializing PaTPar.
bool ResolveSerializedNestedMemberWiseStride(const SerializedReadPlan& plan, int32_t element_version,
                                             uint64_t& bytes_per_element, std::string& failure_reason);

/// Version-specific fixed layout is owned by a single worker-local reader.
struct SerializedNestedFixedLayoutCache
{
    int32_t element_version = -1;
    SerializedEntryLayout layout;
    uint64_t element_stride = 0;
};

/// Reads a nested member-wise vector directly by checked serialized byte offsets.
bool DecodeSerializedNestedFixedColumn(TBufferFile& buffer, const SerializedReadPlan& plan, size_t entry_size,
                                       uint64_t outer_count, uint64_t max_values_per_entry,
                                       SerializedPrimitiveKind primitive_kind,
                                       SerializedNestedFixedLayoutCache& layout_cache,
                                       RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                                       std::string& failure_reason, bool collect_indices,
                                       const SelectionSpanSet* selection = nullptr);

/// Lets ROOT consume selected member-wise prefix actions.
bool ConsumeSerializedSelectedMembers(TBufferFile& buffer, const SerializedReadPlan& plan, int32_t element_version,
                                      uint64_t outer_count, void* outer_collection_scratch,
                                      const std::vector<int>& prefix_element_ids,
                                      std::unique_ptr<TStreamerInfoActions::TActionSequence>& cached_actions,
                                      std::string& failure_reason);

/// Projects nested objects from the serialized scratch object.
bool CollectSerializedSelectedSubtree(const SerializedReadPlan& plan, void* outer_collection_scratch,
                                      uint64_t max_values_per_entry, RootNumericBuffer& values,
                                      std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                      bool collect_indices, const SelectionSpanSet* selection = nullptr);

/// Per-reader physical decode counters.
struct SerializedReadCounters
{
    uint64_t entries = 0;
    uint64_t values = 0;
    uint64_t baskets = 0;
    uint64_t compressed_bytes = 0;
    uint64_t serialized_bytes = 0;
    uint64_t section_reads = 0;
    // Actual executed nested-fixed backends, not the chosen planner kind.
    uint64_t nested_fixed_direct_entries = 0;
    uint64_t nested_fixed_scratch_entries = 0;
};


} // namespace duckdb::rootlake

#endif
