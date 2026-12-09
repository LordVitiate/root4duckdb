#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_offset_reader.hpp"

#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/core/root_lake_common.hpp"


#include <algorithm>
#include <set>
#include <utility>

namespace duckdb::rootlake
{
TTree* FindTree(TFile& file, const std::string& tree_name, const std::string& root_class)
{
    if (!tree_name.empty())
    {
        TTree* tree = nullptr;
        file.GetObject(tree_name.c_str(), tree);
        if (!tree)
        {
            throw InvalidInputException("TTree not found: " + tree_name);
        }
        return tree;
    }
    if (!root_class.empty())
    {
        auto* exact_tree = dynamic_cast<TTree*>(file.Get(root_class.c_str()));
        auto* exact_branch = exact_tree ? FindObjectBranch(*exact_tree, root_class) : nullptr;
        auto* exact_element = dynamic_cast<TBranchElement*>(exact_branch);
        if (exact_element && exact_element->GetClassName() && root_class == exact_element->GetClassName())
        {
            return exact_tree;
        }
    }
    TTree* matched = nullptr;
    std::set<std::string> seen_trees;
    TIter next(file.GetListOfKeys());
    while (auto* key = dynamic_cast<TKey*>(next()))
    {
        if (std::string(key->GetClassName()) != "TTree" || !seen_trees.insert(key->GetName()).second)
        {
            continue;
        }
        auto* tree = dynamic_cast<TTree*>(file.Get(key->GetName()));
        if (!tree)
        {
            continue;
        }
        if (root_class.empty())
        {
            return tree;
        }
        auto* branches = tree->GetListOfBranches();
        for (int i = 0; branches && i < branches->GetEntries(); ++i)
        {
            auto* branch = dynamic_cast<TBranchElement*>(branches->At(i));
            if (branch && branch->GetClassName() && root_class == branch->GetClassName())
            {
                if (matched && matched != tree)
                {
                    throw InvalidInputException("Ambiguous ROOT class tree for " + root_class +
                                                "; select a physical tree/branch path");
                }
                matched = tree;
                break;
            }
        }
    }
    return matched;
}

TBranch* FindObjectBranch(TTree& tree, const std::string& root_class)
{
    auto* branches = tree.GetListOfBranches();
    TBranch* matched = nullptr;
    for (int i = 0; branches && i < branches->GetEntries(); ++i)
    {
        auto* branch = dynamic_cast<TBranchElement*>(branches->At(i));
        if (branch && branch->GetClassName() && root_class == branch->GetClassName())
        {
            if (matched)
            {
                throw InvalidInputException("Ambiguous ROOT class branch for " + root_class +
                                            "; select a physical tree/branch path");
            }
            matched = branch;
        }
    }
    if (matched)
    {
        return matched;
    }
    auto* named = tree.GetBranch(root_class.c_str());
    if (named)
    {
        return named;
    }
    return root_class.empty() && branches && branches->GetEntries() ? dynamic_cast<TBranch*>(branches->At(0)) : nullptr;
}

bool HasSemanticObjectTreePath(TFile& file, const std::string& root_class)
{
    auto* tree = dynamic_cast<TTree*>(file.Get(root_class.c_str()));
    if (!tree)
    {
        return false;
    }
    auto* branch = dynamic_cast<TBranchElement*>(FindObjectBranch(*tree, root_class));
    if (!branch || !branch->GetClassName() || root_class != branch->GetClassName())
    {
        return false;
    }
    auto* root_type = TClass::GetClass(root_class.c_str());
    return root_type && root_type->HasDictionary();
}

uint64_t PhysicalScalarBranchEntries(const std::vector<TBranch*>& branches)
{
    if (branches.empty() || !branches.front() || branches.front()->GetEntries() < 0)
    {
        throw InvalidInputException("ROOT physical scalar relation has invalid branch entry counts");
    }
    const auto entries = branches.front()->GetEntries();
    for (const auto* branch : branches)
    {
        if (!branch || branch->GetEntries() != entries)
        {
            throw InvalidInputException("ROOT physical scalar relation has inconsistent branch entry counts");
        }
    }
    return static_cast<uint64_t>(entries);
}

void CollectBranchTree(TBranch* branch, std::vector<TBranch*>& out)
{
    if (!branch)
    {
        return;
    }
    out.push_back(branch);
    auto* children = branch->GetListOfBranches();
    for (int i = 0; i < children->GetEntries(); ++i)
    {
        CollectBranchTree(dynamic_cast<TBranch*>(children->At(i)), out);
    }
}

bool BranchNameEndsWithToken(const std::string& name, const std::string& token)
{
    if (name == token)
    {
        return true;
    }
    if (name.size() <= token.size())
    {
        return false;
    }
    const auto position = name.size() - token.size();
    if (name.compare(position, token.size(), token) != 0)
    {
        return false;
    }
    const char separator = name[position - 1];
    return separator == '.' || separator == '/' || separator == '_';
}

bool ContainsTokensInOrder(const std::string& name, const std::vector<std::string>& tokens)
{
    size_t position = 0;
    for (const auto& token : tokens)
    {
        const auto found = name.find(token, position);
        if (found == std::string::npos)
        {
            return false;
        }
        position = found + token.size();
    }
    return true;
}

TBranch* FindPhysicalBranch(TBranch* object_branch, const std::vector<std::string>& fields)
{
    if (!object_branch || fields.empty())
    {
        return nullptr;
    }
    std::vector<TBranch*> all;
    CollectBranchTree(object_branch, all);
    const auto& leaf = fields.back();
    const auto dotted = JoinStrings(fields, ".");
    const bool allow_terminal_only = fields.size() == 1;
    TBranch* best = nullptr;
    int best_score = -1;
    for (auto* candidate : all)
    {
        if (!candidate)
        {
            continue;
        }
        const std::string name = candidate->GetName();
        int score = -1;
        if (name == dotted)
        {
            score = 500;
        }
        else if (BranchNameEndsWithToken(name, dotted))
        {
            score = 450;
        }
        else if (ContainsTokensInOrder(name, fields))
        {
            score = 350;
        }
        else if (allow_terminal_only && name == leaf)
        {
            score = 250;
        }
        else if (allow_terminal_only && BranchNameEndsWithToken(name, leaf))
        {
            score = 200;
        }
        if (score < 0 || !HasPersistentBaskets(candidate))
        {
            continue;
        }
        if (candidate->GetListOfBranches() && candidate->GetListOfBranches()->GetEntries() == 0)
        {
            score += 25;
        }
        if (candidate->GetBasketSeek(0) > 0)
        {
            score += 20;
        }
        if (score > best_score)
        {
            best = candidate;
            best_score = score;
        }
    }
    return best;
}

bool HasPersistentBaskets(TBranch* branch)
{
    if (!branch)
    {
        return false;
    }
    const int basket_count = branch->GetWriteBasket() + 1;
    auto* entries = branch->GetBasketEntry();
    if (basket_count <= 0 || !entries)
    {
        return false;
    }
    auto* bytes = branch->GetBasketBytes();
    for (int basket = 0; basket < basket_count; ++basket)
    {
        if (branch->GetBasketSeek(basket) > 0 || (bytes && bytes[basket] > 0) || branch->GetBasket(basket))
        {
            return true;
        }
    }
    return false;
}

PhysicalBranchResolution ResolvePhysicalBranch(TBranch* object_branch, const std::vector<std::string>& fields)
{
    if (!object_branch)
    {
        return {};
    }
    if (auto* exact = FindPhysicalBranch(object_branch, fields))
    {
        return {exact, "exact"};
    }
    auto streamer_fields = fields;
    bool has_alias = false;
    for (auto& field : streamer_fields)
    {
        if (field == "key")
        {
            field = "first";
            has_alias = true;
        }
    }
    if (!streamer_fields.empty() && streamer_fields.back() == "value")
    {
        streamer_fields.back() = "second";
        has_alias = true;
    }
    if (has_alias)
    {
        if (auto* exact = FindPhysicalBranch(object_branch, streamer_fields))
        {
            return {exact, "exact_alias"};
        }
    }
    for (auto field_end = fields.end(); field_end != fields.begin(); --field_end)
    {
        const bool full_path = field_end == fields.end();
        const std::vector<std::string> prefix(fields.begin(), field_end);
        if (auto* ancestor = FindPhysicalBranch(object_branch, prefix))
        {
            return {ancestor, full_path ? "exact" : "ancestor"};
        }
        if (has_alias)
        {
            const auto prefix_size = field_end - fields.begin();
            const std::vector<std::string> streamer_prefix(streamer_fields.begin(),
                                                           streamer_fields.begin() + prefix_size);
            if (auto* ancestor = FindPhysicalBranch(object_branch, streamer_prefix))
            {
                return {ancestor, full_path ? "exact_alias" : "ancestor_alias"};
            }
        }
    }
    if (HasPersistentBaskets(object_branch))
    {
        return {object_branch, "object"};
    }
    std::vector<TBranch*> all;
    CollectBranchTree(object_branch, all);
    TBranch* best = nullptr;
    idx_t best_score = 0;
    bool have_best = false;
    for (auto* candidate : all)
    {
        if (candidate == object_branch || !HasPersistentBaskets(candidate))
        {
            continue;
        }
        const std::string name = candidate->GetName();
        idx_t score = 0;
        for (idx_t i = 0; i < fields.size(); ++i)
        {
            if (!BranchNameEndsWithToken(name, fields[i]))
            {
                continue;
            }
            const auto weight = idx_t(100) - std::min<idx_t>(99, i);
            if (score > std::numeric_limits<idx_t>::max() - weight)
            {
                score = std::numeric_limits<idx_t>::max();
                break;
            }
            score += weight;
        }
        if (!have_best || score > best_score)
        {
            best = candidate;
            best_score = score;
            have_best = true;
        }
    }
    return {best, best ? "proxy" : ""};
}

ResolvedRootPath ResolveRootPath(TFile& file, const std::string& logical_path, const std::string& requested_tree)
{
    ResolvedRootPath result;
    result.path = ParsePath(logical_path);
    std::string physical_tree_path;
    std::vector<std::string> physical_fields;
    auto* physical_tree = FindPhysicalPathTree(file, logical_path, physical_tree_path, physical_fields);
    if (physical_tree && !HasSemanticObjectTreePath(file, result.path.root_class))
    {
        result.path.root_class = physical_tree_path;
        result.path.fields = std::move(physical_fields);
        if (result.path.fields.empty())
        {
            throw InvalidInputException("ROOT physical path selects a TTree, not a branch: " + logical_path);
        }
        if (!requested_tree.empty() && requested_tree != physical_tree_path)
        {
            throw InvalidInputException("ROOT path tree differs from requested tree: " + logical_path);
        }
        result.tree = physical_tree;
        result.physical_branch = ResolvePhysicalTreeBranch(*physical_tree, result.path.fields);
        if (!result.physical_branch && result.path.fields.size() > 1 && result.path.fields.back() == "value")
        {
            auto parent_fields = result.path.fields;
            parent_fields.pop_back();
            auto* parent = ResolvePhysicalTreeBranch(*physical_tree, parent_fields);
            if (parent && !PhysicalPrimitiveCollectionType(*parent).empty())
            {
                result.physical_branch = parent;
                result.path.fields = std::move(parent_fields);
            }
        }
        if (!result.physical_branch)
        {
            throw InvalidInputException("ROOT physical branch is absent: " + logical_path);
        }
        auto* leaves = result.physical_branch->GetListOfLeaves();
        auto* branches = result.physical_branch->GetListOfBranches();
        auto* leaf = leaves && leaves->GetEntries() == 1 ? dynamic_cast<TLeaf*>(leaves->At(0)) : nullptr;
        const auto* leaf_type = leaf ? leaf->GetTypeName() : nullptr;
        const auto vector_type = PhysicalPrimitiveVectorType(*result.physical_branch);
        if (vector_type.empty() &&
            (!leaf_type || !IsPrimitiveType(leaf_type) || (branches && branches->GetEntries() != 0)))
        {
            throw NotImplementedException("ROOT physical path is not a primitive leaf: " + logical_path);
        }
        result.physical_mode = "exact";
        const auto* top_level_branch = physical_tree->GetListOfBranches()->FindObject(
            JoinStrings(result.path.fields, ".").c_str());
        const size_t parent_depth = top_level_branch == result.physical_branch ? 0 : result.path.fields.size() - 1;
        for (size_t i = 0; i < parent_depth; ++i)
        {
            std::vector<std::string> parent_fields;
            parent_fields.reserve(i + 1);
            for (size_t parent_index = 0; parent_index <= i; ++parent_index)
            {
                parent_fields.push_back(result.path.fields[parent_index]);
            }
            auto* parent = ResolvePhysicalTreeBranch(*physical_tree, parent_fields);
            if (!parent)
            {
                throw InvalidInputException("ROOT physical parent branch is missing: " +
                                            JoinStrings(parent_fields, "."));
            }
            PathLevel level;
            level.name = result.path.fields[i];
            auto* element = dynamic_cast<TBranchElement*>(parent);
            const std::string parent_class = element && element->GetClassName() ? element->GetClassName() : "";
            const std::string clone_class = element && element->GetClonesName() ? element->GetClonesName() : "";
            level.type = parent_class == "TClonesArray" && !clone_class.empty()
                             ? parent_class + "<" + clone_class + ">" : parent_class;
            level.is_container = parent_class == "TClonesArray" || IsContiguousVectorType(parent_class) ||
                                 IsAssociativeContainerType(parent_class);
            level.cumulative_offset = -1;
            result.levels.push_back(std::move(level));
        }
        PathLevel terminal;
        terminal.name = result.path.fields.back();
        if (!vector_type.empty())
        {
            terminal.type = vector_type;
            terminal.is_primitive = true;
            terminal.is_container = true;
            terminal.cumulative_offset = -1;
            terminal.element_size = PrimitiveTypeSize(vector_type);
            ResolvePathLevelAccess(terminal);
            result.levels.push_back(std::move(terminal));
            return result;
        }
        terminal.type = leaf_type;
        terminal.is_string = dynamic_cast<TLeafC*>(leaf) != nullptr;
        terminal.is_primitive = !terminal.is_string;
        terminal.cumulative_offset = -1;
        terminal.element_size = PrimitiveTypeSize(terminal.type);
        const auto length = leaf->GetLenStatic();
        terminal.is_container = !terminal.is_string && !dynamic_cast<TBranchElement*>(result.physical_branch) &&
                                leaf->GetLeafCount() != nullptr;
        if (terminal.is_container && length != 1)
        {
            throw NotImplementedException("ROOT variable leaf with fixed inner dimensions is unsupported: " +
                                          logical_path);
        }
        if (!terminal.is_string && length > 1)
        {
            terminal.is_fixed_array = true;
            terminal.fixed_array_length = static_cast<uint64_t>(length);
            terminal.array_dimensions = {static_cast<uint32_t>(length)};
        }
        if (!terminal.element_size)
        {
            throw NotImplementedException("ROOT physical leaf has unsupported primitive type: " + logical_path);
        }
        ResolvePathLevelAccess(terminal);
        result.levels.push_back(std::move(terminal));
        return result;
    }
    result.root_class = TClass::GetClass(result.path.root_class.c_str());
    if (!result.root_class || !result.root_class->HasDictionary())
    {
        throw InvalidInputException("ROOT dictionary is unavailable for " + result.path.root_class);
    }
    result.tree = FindTree(file, requested_tree, result.path.root_class);
    if (!result.tree)
    {
        throw InvalidInputException("ROOT class tree is unavailable for " + logical_path);
    }
    result.object_branch = FindObjectBranch(*result.tree, result.path.root_class);
    if (!result.object_branch)
    {
        throw InvalidInputException("ROOT class branch is unavailable for " + logical_path);
    }
    result.levels = PathResolver::Resolve(result.root_class, result.path.fields);
    const auto physical = ResolvePhysicalBranch(result.object_branch, result.path.fields);
    result.physical_branch = physical.branch;
    result.physical_mode = physical.mode;
    return result;
}

std::string SchemaFingerprint(const std::string& root_class, const std::vector<PathLevel>& levels)
{
    uint64_t hash = FNV1a64(root_class);
    for (const auto& level : levels)
    {
        hash = FNV1a64(level.name, hash);
        hash = FNV1a64(level.type, hash);
        hash = FNV1a64(&level.offset_in_parent, sizeof(level.offset_in_parent), hash);
        const uint8_t flags = static_cast<uint8_t>((level.is_pointer ? 1 : 0) | (level.is_container ? 2 : 0) |
                                                   (level.is_primitive ? 4 : 0) | (level.is_string ? 8 : 0) |
                                                   (level.is_fixed_array ? 16 : 0));
        hash = FNV1a64(&flags, sizeof(flags), hash);
        hash = FNV1a64(&level.fixed_array_length, sizeof(level.fixed_array_length), hash);
        for (const auto dimension : level.array_dimensions)
        {
            hash = FNV1a64(&dimension, sizeof(dimension), hash);
        }
    }
    return Hex64(hash);
}

} // namespace duckdb::rootlake
