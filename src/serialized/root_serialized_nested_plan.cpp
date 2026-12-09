#include "root4duckdb/serialized/root_serialized_plan_candidates.hpp"
#include "root4duckdb/serialized/root_serialized_plan_layout.hpp"

#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_streamer_members.hpp"
#include "root4duckdb/reader/root_offset_types.hpp"

#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_headers.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace duckdb::rootlake::serialized_plan
{

bool ConfigureNestedFixedProjection(const ParsedPath& path, const std::vector<PathLevel>& levels,
                                    TClass* outer_element_class, SerializedReadPlan& plan)
{
    // Nested fixed-array projection is part of the serialized-first default.
    // The planner still rejects unsupported shapes and the decoder verifies
    // each frame before accepting its byte offsets.
    const auto reject = [&](const std::string& reason)
    {
        RootDebug("SERIALIZED.NESTED_FIXED_PLAN_REJECT", "path=" + plan.logical_path + " reason=" + reason);
        return false;
    };
    if (path.fields.size() != 3 || levels.size() != 3)
    {
        return reject("requires exactly three persistent path levels");
    }
    if (!outer_element_class || !levels[0].klass || !levels[1].is_container ||
        !IsContiguousVectorType(levels[1].type) || levels[1].is_pointer || !levels[1].klass || !levels[1].element_class)
    {
        return reject("nested field must be an inline vector of objects (type=" + levels[1].type +
                      ", is_container=" + std::to_string(levels[1].is_container) +
                      ", has_value_class=" + std::to_string(levels[1].element_class != nullptr) + ")");
    }
    if (!levels[2].is_primitive || !levels[2].is_fixed_array || levels[2].is_pointer || levels[2].is_container)
    {
        return reject("terminal field must be a fixed primitive array (type=" + levels[2].type +
                      ", is_primitive=" + std::to_string(levels[2].is_primitive) +
                      ", is_fixed_array=" + std::to_string(levels[2].is_fixed_array) + ")");
    }
    auto* outer_streamer = outer_element_class->GetStreamerInfo();
    auto* outer_elements = outer_streamer ? outer_streamer->GetElements() : nullptr;
    if (!outer_elements)
    {
        return reject("outer element class lacks streamer members");
    }
    auto* nested_proxy = levels[1].klass->GetCollectionProxy();
    if (!nested_proxy || nested_proxy->GetValueClass() != levels[1].element_class || nested_proxy->HasPointers())
    {
        return reject("nested collection proxy has an incompatible value class or pointers");
    }
    int selected_index = -1;
    TStreamerElement* selected_member = nullptr;
    if (!FindDirectStreamerMember(outer_elements, path.fields[1], selected_member, selected_index))
    {
        return reject("outer element has invalid streamer member");
    }
    if (selected_member && (selected_member->IsaPointer() || selected_member->GetArrayDim() != 0 ||
                            selected_member->GetClassPointer() != levels[1].klass))
    {
        return reject("outer nested collection streamer member shape or class differs");
    }
    if (selected_index < 0)
    {
        return reject("nested collection member missing from dictionary streamer");
    }
    auto* nested_streamer = levels[1].element_class->GetStreamerInfo();
    auto* nested_elements = nested_streamer ? nested_streamer->GetElements() : nullptr;
    if (!nested_elements)
    {
        return reject("nested element class lacks streamer members");
    }
    TStreamerElement* target = nullptr;
    int target_index = -1;
    if (!FindDirectStreamerMember(nested_elements, path.fields[2], target, target_index))
    {
        return reject("nested element has invalid streamer member");
    }
    uint32_t target_width = 0;
    std::string width_reason;
    if (!target || !FixedPrimitiveWidth(target, target_width, width_reason))
    {
        return reject("fixed member is missing or has non-fixed encoding: " + width_reason);
    }
    std::vector<uint32_t> dimensions;
    const auto array_length = FixedArrayLength(target, &dimensions);
    const auto type =
        PrimitiveBaseType(StreamerPrimitiveType(target->GetType(), target->GetTypeName() ? target->GetTypeName() : ""));
    const auto value_width = PrimitiveTypeSize(type);
    if (!array_length || !value_width || array_length > std::numeric_limits<uint64_t>::max() / value_width ||
        target_width != array_length * value_width ||
        ClassifySerializedPrimitive(type) == SerializedPrimitiveKind::UNKNOWN)
    {
        return reject("fixed member primitive width, dimensions, or encoding are unsupported");
    }
    plan.Select(SerializedProjectionKind::NESTED_FIXED_MEMBER);
    plan.container_name = levels[0].name;
    plan.element_class = outer_element_class->GetName();
    plan.projected_member_name = path.fields[1];
    plan.nested_member_name = path.fields[2];
    plan.nested_container_class = levels[1].klass;
    plan.nested_element_class = levels[1].element_class;
    plan.outer_container_class = levels[0].klass;
    plan.outer_element_class = outer_element_class;
    plan.schema_fingerprint = SchemaFingerprint(path.root_class, levels);
    plan.projection_levels = levels;
    plan.projection_levels.front().offset_in_parent = 0;
    plan.projection_levels.front().cumulative_offset = 0;
    plan.streamer_version =
        static_cast<uint32_t>(std::max(0, static_cast<int>(outer_element_class->GetClassVersion())));
    plan.value_type = type;
    plan.value_bytes = value_width;
    plan.fixed_array_length = array_length;
    plan.array_dimensions = std::move(dimensions);
    plan.index_depth = IndexDepth(levels);
    for (int i = 0; i < selected_index; ++i)
    {
        plan.prefix_element_ids.push_back(i);
    }
    return true;
}

} // namespace duckdb::rootlake::serialized_plan
