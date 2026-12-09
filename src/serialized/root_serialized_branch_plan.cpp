#include "root4duckdb/serialized/root_serialized_plan_candidates.hpp"

#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_offset_types.hpp"
#include "root4duckdb/reader/root_streamer_members.hpp"

#include "root4duckdb/core/root_headers.hpp"

#include <algorithm>
#include <set>

namespace duckdb::rootlake::serialized_plan
{

static int RootSelectedElement(TClass* root_class, const std::string& field)
{
    const auto match = FindStreamerMember(root_class, field);
    return match ? match->RootIndex() : -1;
}

bool IsTopObjectBranch(TBranch* branch, TClass* root_class)
{
    auto* element = dynamic_cast<TBranchElement*>(branch);
    if (!element || !root_class)
    {
        return false;
    }
    const std::string branch_class = element->GetClassName() ? element->GetClassName() : "";
    // GetMother distinguishes top-level branches from split children.
    return branch->GetMother() == branch && branch_class == root_class->GetName();
}

bool ConfigureLeafProjection(const ParsedPath& path, const std::vector<PathLevel>& levels, TBranch* branch,
                             SerializedReadPlan& plan)
{
    auto* children = branch ? branch->GetListOfBranches() : nullptr;
    auto* leaves = branch ? branch->GetListOfLeaves() : nullptr;
    const auto vector_type = branch ? PhysicalPrimitiveVectorType(*branch) : std::string();
    if (!vector_type.empty() && !levels.empty() && levels.back().is_container &&
        levels.back().is_primitive && !levels.back().is_pointer && IndexDepth(levels) == 1 &&
        PrimitiveBaseType(levels.back().type) == vector_type &&
        ClassifySerializedPrimitive(vector_type) != SerializedPrimitiveKind::UNKNOWN)
    {
        plan.Select(SerializedProjectionKind::LEAF_BRANCH);
        std::get<SerializedLeafBranchProjection>(plan.projection).framed_vector = true;
        plan.value_type = vector_type;
        plan.schema_fingerprint = SchemaFingerprint(path.root_class, levels);
        plan.projection_levels = levels;
        plan.value_bytes = PrimitiveTypeSize(vector_type);
        plan.index_depth = 1;
        return true;
    }
    if (!branch || (children && children->GetEntries() != 0) || !leaves || leaves->GetEntries() != 1 ||
        levels.empty() || !levels.back().is_primitive || levels.back().is_pointer)
    {
        return false;
    }
    auto* leaf = dynamic_cast<TLeaf*>(leaves->At(0));
    const std::string leaf_type = leaf && leaf->GetTypeName() ? leaf->GetTypeName() : "";
    const bool compressed_float_leaf = leaf_type == "Float16_t" || leaf_type == "Double32_t";
    if (!leaf || (!IsPrimitiveType(leaf_type) && !compressed_float_leaf))
    {
        return false;
    }
    size_t container_depth = 0;
    for (const auto& level : levels)
    {
        container_depth += level.is_container ? 1U : 0U;
    }
    if (container_depth > 1)
    {
        return false;
    }
    const auto value_type = PrimitiveBaseType(levels.back().type);
    if (!PrimitiveTypeSize(value_type))
    {
        return false;
    }
    plan.Select(SerializedProjectionKind::LEAF_BRANCH);
    plan.value_type = value_type;
    plan.schema_fingerprint = SchemaFingerprint(path.root_class, levels);
    plan.projection_levels = levels;
    plan.value_bytes = PrimitiveTypeSize(value_type);
    plan.index_depth = IndexDepth(levels);
    return true;
}

bool ConfigureCollectionBranchProjection(TClass* root_class, const ParsedPath& path,
                                         const std::vector<PathLevel>& levels, TBranch* branch,
                                         SerializedReadPlan& plan)
{
    auto* branch_element = dynamic_cast<TBranchElement*>(branch);
    if (!root_class || !branch_element || levels.size() != 2 || path.fields.size() != 2)
    {
        return false;
    }
    auto* children = branch_element->GetListOfBranches();
    if (children->GetEntries() != 0 || !levels[0].is_container || levels[0].is_pointer || levels[0].element_class ||
        !levels[1].is_primitive || levels[1].is_pointer || levels[1].is_container || path.fields[1] != "value" ||
        !BranchNameEndsWithToken(branch_element->GetName() ? branch_element->GetName() : "", levels[0].name))
    {
        return false;
    }
    const auto container_kind = TemplatePrimaryName(levels[0].type);
    const bool primitive_vector = container_kind == "vector";
    const bool primitive_set = container_kind == "set" || container_kind == "multiset" ||
                               container_kind == "unordered_set" || container_kind == "unordered_multiset";
    if (!primitive_vector && !primitive_set)
    {
        return false;
    }
    auto* proxy = branch_element->GetCollectionProxy();
    if (!proxy && levels[0].klass)
    {
        proxy = levels[0].klass->GetCollectionProxy();
    }
    if (!proxy || proxy->GetValueClass() || proxy->HasPointers())
    {
        return false;
    }
    const auto value_type = PrimitiveBaseType(levels[1].type);
    // std::vector<bool> is bit-packed and is not compatible with the ordinary
    // primitive collection traversal used by OffsetValueReader.
    if ((primitive_vector && (value_type == "bool" || value_type == "Bool_t")) || !PrimitiveTypeSize(value_type) ||
        ClassifySerializedPrimitive(value_type) == SerializedPrimitiveKind::UNKNOWN)
    {
        return false;
    }
    auto* streamer = branch_element->GetInfo();
    auto* elements = streamer ? streamer->GetElements() : nullptr;
    const int selected_id = branch_element->GetID();
    auto* selected_element = elements && selected_id >= 0 && selected_id < elements->GetEntries()
                                 ? dynamic_cast<TStreamerElement*>(elements->At(selected_id))
                                 : nullptr;
    if (!selected_element || levels[0].name != selected_element->GetName())
    {
        return false;
    }
    plan.Select(SerializedProjectionKind::COLLECTION_BRANCH);
    plan.value_type = value_type;
    plan.schema_fingerprint = SchemaFingerprint(path.root_class, levels);
    plan.scratch_class = root_class;
    plan.projected_member_name = selected_element->GetName();
    plan.root_action_ids = {selected_id};
    plan.projection_levels = levels;
    // Decode the selected branch action at byte zero into private root-class scratch.
    plan.value_bytes = PrimitiveTypeSize(value_type);
    plan.index_depth = IndexDepth(levels);
    return true;
}

bool ConfigureInlineObjectBranchProjection(TClass* root_class, const ParsedPath& path,
                                           const std::vector<PathLevel>& levels, TBranch* branch,
                                           SerializedReadPlan& plan)
{
    auto* branch_element = dynamic_cast<TBranchElement*>(branch);
    if (!root_class || !branch_element || levels.size() < 2 || path.fields.size() != levels.size())
    {
        return false;
    }
    auto* children = branch_element->GetListOfBranches();
    if (branch_element->GetMother() == branch_element || children->GetEntries() != 0 ||
        levels.front().is_primitive || levels.front().is_string || levels.front().is_container ||
        levels.front().is_pointer || !levels.front().klass || !levels.back().is_primitive ||
        levels.back().is_pointer ||
        !BranchNameEndsWithToken(branch_element->GetName() ? branch_element->GetName() : "", levels.front().name))
    {
        return false;
    }
    if (root_class->HasCustomStreamerMember() || root_class->GetStreamer() ||
        levels.front().klass->HasCustomStreamerMember() || levels.front().klass->GetStreamer() ||
        std::any_of(levels.begin(), levels.end(),
                    [](const PathLevel& level)
                    {
                        return level.is_pointer;
                    }))
    {
        return false;
    }
    const auto value_type = PrimitiveBaseType(levels.back().type);
    if (!PrimitiveTypeSize(value_type) || ClassifySerializedPrimitive(value_type) == SerializedPrimitiveKind::UNKNOWN)
    {
        return false;
    }
    auto* streamer = branch_element->GetInfo();
    auto* elements = streamer ? streamer->GetElements() : nullptr;
    const int selected_id = branch_element->GetID();
    auto* selected_element = elements && selected_id >= 0 && selected_id < elements->GetEntries()
                                 ? dynamic_cast<TStreamerElement*>(elements->At(selected_id))
                                 : nullptr;
    if (!selected_element || selected_element->IsaPointer() || levels.front().name != selected_element->GetName())
    {
        return false;
    }
    auto* selected_class = selected_element->GetClassPointer();
    if (!selected_class || std::string(selected_class->GetName()) != levels.front().klass->GetName())
    {
        return false;
    }
    plan.Select(SerializedProjectionKind::ROOT_SELECTED_SUBTREE);
    plan.value_type = value_type;
    plan.schema_fingerprint = SchemaFingerprint(path.root_class, levels);
    plan.scratch_class = root_class;
    plan.projected_member_name = selected_element->GetName();
    plan.root_action_ids = {selected_id};
    plan.projection_levels = levels;
    plan.streamer_version = static_cast<uint32_t>(std::max(0, static_cast<int>(root_class->GetClassVersion())));
    plan.value_bytes = PrimitiveTypeSize(value_type);
    plan.index_depth = IndexDepth(levels);
    return true;
}

bool ConfigureRootProjection(TClass* root_class, const ParsedPath& path, const std::vector<PathLevel>& levels,
                             SerializedReadPlan& plan, std::string& reason)
{
    if (!root_class || levels.empty() || levels.front().is_pointer || !levels.back().is_primitive)
    {
        reason = "unsplit root projection requires a non-pointer numeric path";
        return false;
    }
    if (root_class->HasCustomStreamerMember() || root_class->GetStreamer())
    {
        reason = "unsplit top-level class uses a custom streamer";
        return false;
    }
    const int selected = RootSelectedElement(root_class, path.fields.front());
    if (selected < 0)
    {
        reason = "top-level selected member is absent from ROOT streamer actions";
        return false;
    }
    plan.Select(SerializedProjectionKind::ROOT_SELECTED_SUBTREE);
    plan.value_type = PrimitiveBaseType(levels.back().type);
    plan.schema_fingerprint = SchemaFingerprint(path.root_class, levels);
    plan.scratch_class = root_class;
    plan.projection_levels = levels;
    auto* root_streamer = root_class->GetStreamerInfo();
    auto* root_elements = root_streamer ? root_streamer->GetElements() : nullptr;
    auto* selected_element = root_elements && selected < root_elements->GetEntries()
                                 ? dynamic_cast<TStreamerElement*>(root_elements->At(selected))
                                 : nullptr;
    if (!selected_element)
    {
        reason = "top-level selected ROOT action has no persistent element metadata";
        return false;
    }
    plan.projected_member_name = selected_element->GetName();
    plan.root_action_ids.reserve(static_cast<size_t>(selected) + 1U);
    for (int i = 0; i <= selected; ++i)
    {
        plan.root_action_ids.push_back(i);
    }
    plan.streamer_version = static_cast<uint32_t>(std::max(0, static_cast<int>(root_class->GetClassVersion())));
    plan.value_bytes = PrimitiveTypeSize(plan.value_type);
    plan.index_depth = IndexDepth(levels);
    return plan.value_bytes != 0;
}

} // namespace duckdb::rootlake::serialized_plan
