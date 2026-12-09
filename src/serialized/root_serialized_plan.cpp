#include "root4duckdb/serialized/root_serialized_plan.hpp"
#include "root4duckdb/serialized/root_serialized_plan_candidates.hpp"
#include "root4duckdb/serialized/root_serialized_plan_layout.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_streamer_members.hpp"
#include "root4duckdb/core/root_text.hpp"

#include "root4duckdb/core/root_headers.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace duckdb::rootlake
{

bool SerializedReadPlan::Supported() const noexcept
{
    return !std::holds_alternative<SerializedPlanRejected>(projection);
}

bool SerializedReadPlan::Is(SerializedProjectionKind kind) const noexcept
{
    switch (kind)
    {
    case SerializedProjectionKind::FIXED_MEMBER:
        return std::holds_alternative<SerializedFixedProjection>(projection);
    case SerializedProjectionKind::NESTED_PRIMITIVE_VECTOR:
        return std::holds_alternative<SerializedNestedPrimitiveProjection>(projection);
    case SerializedProjectionKind::SELECTED_SUBTREE:
        return std::holds_alternative<SerializedSelectedSubtreeProjection>(projection);
    case SerializedProjectionKind::LEAF_BRANCH:
        return std::holds_alternative<SerializedLeafBranchProjection>(projection);
    case SerializedProjectionKind::ROOT_SELECTED_SUBTREE:
        return std::holds_alternative<SerializedRootSubtreeProjection>(projection);
    case SerializedProjectionKind::COLLECTION_BRANCH:
        return std::holds_alternative<SerializedCollectionBranchProjection>(projection);
    case SerializedProjectionKind::NESTED_FIXED_MEMBER:
        return std::holds_alternative<SerializedNestedFixedProjection>(projection);
    }
    return false;
}

SerializedProjectionKind SerializedReadPlan::Kind() const
{
    for (const auto kind : {SerializedProjectionKind::FIXED_MEMBER, SerializedProjectionKind::NESTED_PRIMITIVE_VECTOR,
                            SerializedProjectionKind::SELECTED_SUBTREE, SerializedProjectionKind::LEAF_BRANCH,
                            SerializedProjectionKind::ROOT_SELECTED_SUBTREE,
                            SerializedProjectionKind::COLLECTION_BRANCH, SerializedProjectionKind::NESTED_FIXED_MEMBER})
    {
        if (Is(kind))
        {
            return kind;
        }
    }
    throw std::logic_error("unsupported serialized plan has no projection kind");
}

const std::string& SerializedReadPlan::RejectionReason() const noexcept
{
    static const std::string empty;
    const auto* rejected = std::get_if<SerializedPlanRejected>(&projection);
    return rejected ? rejected->reason : empty;
}

void SerializedReadPlan::Select(SerializedProjectionKind kind)
{
    switch (kind)
    {
    case SerializedProjectionKind::FIXED_MEMBER:
        projection.emplace<SerializedFixedProjection>();
        return;
    case SerializedProjectionKind::NESTED_PRIMITIVE_VECTOR:
        projection.emplace<SerializedNestedPrimitiveProjection>();
        return;
    case SerializedProjectionKind::SELECTED_SUBTREE:
        projection.emplace<SerializedSelectedSubtreeProjection>();
        return;
    case SerializedProjectionKind::LEAF_BRANCH:
        projection.emplace<SerializedLeafBranchProjection>();
        return;
    case SerializedProjectionKind::ROOT_SELECTED_SUBTREE:
        projection.emplace<SerializedRootSubtreeProjection>();
        return;
    case SerializedProjectionKind::COLLECTION_BRANCH:
        projection.emplace<SerializedCollectionBranchProjection>();
        return;
    case SerializedProjectionKind::NESTED_FIXED_MEMBER:
        projection.emplace<SerializedNestedFixedProjection>();
        return;
    }
}

void SerializedReadPlan::Reject(std::string reason)
{
    projection.emplace<SerializedPlanRejected>(SerializedPlanRejected{std::move(reason)});
}

SerializedReadPlan BuildSerializedReadPlan(TClass* root_class, const ParsedPath& path, TBranch* physical_branch,
                                           const std::vector<PathLevel>& levels)
{
    SerializedReadPlan plan;
    plan.logical_path = "/" + path.root_class + "/" + JoinStrings(path.fields, "/");
    plan.root_class = path.root_class;
    plan.physical_branch_name = physical_branch && physical_branch->GetName() ? physical_branch->GetName() : "";
    auto reject = [&](std::string reason)
    {
        plan.Reject(std::move(reason));
        return plan;
    };
    if (!physical_branch)
    {
        return reject("missing ROOT physical branch");
    }
    if (!root_class)
    {
        if (serialized_plan::ConfigureLeafProjection(path, levels, physical_branch, plan))
        {
            return plan;
        }
        return reject("ROOT physical primitive leaf cannot be decoded");
    }
    if (serialized_plan::IsTopObjectBranch(physical_branch, root_class))
    {
        std::string reason;
        if (serialized_plan::ConfigureRootProjection(root_class, path, levels, plan, reason))
        {
            return plan;
        }
        return reject(std::move(reason));
    }
    if (serialized_plan::ConfigureLeafProjection(path, levels, physical_branch, plan))
    {
        return plan;
    }
    if (serialized_plan::ConfigureCollectionBranchProjection(root_class, path, levels, physical_branch, plan))
    {
        return plan;
    }
    if (serialized_plan::ConfigureInlineObjectBranchProjection(root_class, path, levels, physical_branch, plan))
    {
        return plan;
    }
    if (physical_branch->GetListOfBranches()->GetEntries() > 0)
    {
        return reject("physical ancestor is split into persistent child branches");
    }
    if (levels.empty() || !levels[0].is_container || !IsContiguousVectorType(levels[0].type) || levels[0].is_pointer ||
        !levels[0].element_class)
    {
        return reject("outer field is not a supported primitive collection or std::vector<object>");
    }
    if (!BranchNameEndsWithToken(plan.physical_branch_name, levels[0].name))
    {
        return reject("physical branch '" + plan.physical_branch_name + "' is not the vector ancestor '" +
                      levels[0].name + "'");
    }
    const auto outer_offset = levels[0].offset_in_parent;
    const int root_size = root_class->Size();
    const int outer_container_size = levels[0].klass ? levels[0].klass->Size() : 0;
    if (outer_offset < 0 || !levels[0].klass || root_size <= 0 || outer_container_size <= 0 ||
        outer_offset > root_size || outer_container_size > root_size - outer_offset)
    {
        return reject("outer vector memory offset is outside the ROOT object");
    }
    auto* element_class = levels[0].element_class;
    auto* streamer = element_class->GetStreamerInfo();
    if (!streamer)
    {
        return reject("vector element class has no TStreamerInfo");
    }
    auto* elements = streamer->GetElements();
    if (!elements)
    {
        return reject("vector element streamer has no elements");
    }
    // ROOT consumes variable-width prefixes before the framed nested primitive column.
    const bool nested_primitive_vector = path.fields.size() == 3 && levels.size() == 3 && path.fields[2] == "value" &&
                                         levels[1].is_container && IsContiguousVectorType(levels[1].type) &&
                                         !levels[1].is_pointer && !levels[1].element_class && levels[2].is_primitive &&
                                         !levels[2].is_pointer && !levels[2].is_container;
    if (nested_primitive_vector)
    {
        TStreamerElement* target = nullptr;
        int target_index = -1;
        if (!FindDirectStreamerMember(elements, path.fields[1], target, target_index))
        {
            return reject("unexpected non-streamer element");
        }
        if (!target)
        {
            return reject("nested vector member is inherited or absent from element streamer");
        }
        if (target->IsaPointer() || target->GetArrayDim() != 0)
        {
            return reject("nested vector member is a pointer or fixed array");
        }
        if (target->GetStreamer())
        {
            return reject("nested vector member has a custom ROOT streamer");
        }
        auto* target_class = target->GetClassPointer();
        auto* target_proxy = target_class ? target_class->GetCollectionProxy() : nullptr;
        if (!target_proxy || target_proxy->GetValueClass() || target_proxy->HasPointers())
        {
            return reject("nested vector does not contain inline primitive values");
        }
        const auto scalar_type = PrimitiveBaseType(levels[2].type);
        const auto scalar_width = PrimitiveTypeSize(scalar_type);
        if (!scalar_width || ClassifySerializedPrimitive(scalar_type) == SerializedPrimitiveKind::UNKNOWN)
        {
            return reject("nested vector primitive type is unsupported: " + scalar_type);
        }
        plan.Select(SerializedProjectionKind::NESTED_PRIMITIVE_VECTOR);
        plan.container_name = levels[0].name;
        plan.element_class = element_class->GetName();
        plan.projected_member_name = path.fields[1];
        plan.value_type = scalar_type;
        plan.schema_fingerprint = SchemaFingerprint(path.root_class, levels);
        plan.outer_container_class = levels[0].klass;
        plan.outer_element_class = element_class;
        for (int i = 0; i < target_index; ++i)
        {
            plan.prefix_element_ids.push_back(i);
        }
        plan.streamer_version = static_cast<uint32_t>(std::max(0, static_cast<int>(element_class->GetClassVersion())));
        plan.value_bytes = scalar_width;
        plan.fixed_array_length = 1;
        plan.index_depth = 2;
        return plan;
    }
    if (path.fields.size() >= 3)
    {
        if (serialized_plan::ConfigureNestedFixedProjection(path, levels, element_class, plan))
        {
            return plan;
        }
        std::string failure_reason;
        if (ConfigureSerializedDeepProjection(path, levels, element_class, plan, failure_reason))
        {
            return plan;
        }
        return reject(std::move(failure_reason));
    }
    if (path.fields.size() != 2 || levels.size() != 2)
    {
        return reject("serialized reader requires vector<object>/primitive-member or "
                      "vector<object>/vector<primitive>/value or "
                      "vector<object>/<inline subtree>/.../primitive");
    }
    if (!levels[1].is_primitive || levels[1].is_pointer || levels[1].is_container)
    {
        return reject("terminal field is not a fixed primitive member");
    }
    auto selected_subtree_or_reject = [&](std::string fixed_reason)
    {
        std::string selected_reason;
        if (ConfigureSerializedDeepProjection(path, levels, element_class, plan, selected_reason))
        {
            return plan;
        }
        return reject(std::move(fixed_reason) + "; selected action projection: " + selected_reason);
    };
    uint64_t prefix_width = 0;
    TStreamerElement* target = nullptr;
    for (int i = 0; i < elements->GetEntries(); ++i)
    {
        auto* element = dynamic_cast<TStreamerElement*>(elements->At(i));
        if (!element)
        {
            return reject("unexpected non-streamer element");
        }
        if (!element->IsBase() && path.fields[1] == element->GetName())
        {
            target = element;
            break;
        }
        uint32_t element_width = 0;
        std::string reason;
        if (!FixedStreamerWidth(element, element_width, reason))
        {
            return selected_subtree_or_reject(reason);
        }
        prefix_width += element_width;
        if (prefix_width > std::numeric_limits<uint32_t>::max())
        {
            return reject("serialized member prefix exceeds 32-bit offset");
        }
    }
    if (!target)
    {
        return selected_subtree_or_reject("terminal member is inherited or absent from element streamer");
    }
    uint32_t target_width = 0;
    std::string target_reason;
    if (!FixedPrimitiveWidth(target, target_width, target_reason))
    {
        return selected_subtree_or_reject(target_reason);
    }
    std::vector<uint32_t> dimensions;
    const auto array_length = FixedArrayLength(target, &dimensions);
    const auto persistent_target_type =
        StreamerPrimitiveType(target->GetType(), target->GetTypeName() ? target->GetTypeName() : "");
    const auto scalar_width = PrimitiveTypeSize(persistent_target_type);
    if (!array_length || !scalar_width || target_width != array_length * scalar_width)
    {
        return reject("terminal member has unsupported persistent width");
    }
    plan.Select(SerializedProjectionKind::FIXED_MEMBER);
    plan.container_name = levels[0].name;
    plan.element_class = element_class->GetName();
    plan.projected_member_name = target->GetName();
    plan.value_type = PrimitiveBaseType(persistent_target_type);
    plan.schema_fingerprint = SchemaFingerprint(path.root_class, levels);
    plan.outer_container_class = levels[0].klass;
    plan.outer_element_class = element_class;
    plan.streamer_version = static_cast<uint32_t>(std::max(0, static_cast<int>(element_class->GetClassVersion())));
    plan.bytes_before_value_per_element = static_cast<uint32_t>(prefix_width);
    plan.value_bytes = scalar_width;
    plan.fixed_array_length = array_length;
    plan.array_dimensions = std::move(dimensions);
    plan.index_depth = 1 + (array_length > 1 ? std::max<idx_t>(1, plan.array_dimensions.size()) : 0);
    return plan;
}

} // namespace duckdb::rootlake
