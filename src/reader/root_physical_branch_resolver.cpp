#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/core/root_text.hpp"
#include "duckdb/common/exception.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace duckdb::rootlake
{
std::string PhysicalBranchComponent(const std::string& name, const std::string& parent)
{
    std::string component = name;
    if (!parent.empty() && component.compare(0, parent.size(), parent) == 0)
    {
        component.erase(0, parent.size());
    }
    while (!component.empty() && (component.front() == '.' || component.front() == '/'))
    {
        component.erase(component.begin());
    }
    while (!component.empty() && (component.back() == '.' || component.back() == '/'))
    {
        component.pop_back();
    }
    while (!component.empty() && component.back() == ']')
    {
        const auto start = component.rfind('[');
        if (start == std::string::npos || start + 1 == component.size() - 1)
        {
            break;
        }
        const auto first_digit = component.data() + start + 1;
        const auto last_digit = component.data() + component.size() - 1;
        if (!std::all_of(first_digit, last_digit, [](char digit) { return digit >= '0' && digit <= '9'; }))
        {
            break;
        }
        component.resize(start);
    }
    std::replace(component.begin(), component.end(), '.', '/');
    return component;
}

std::string PhysicalPrimitiveVectorType(TBranch& branch)
{
    auto* element = dynamic_cast<TBranchElement*>(&branch);
    auto* children = branch.GetListOfBranches();
    if (!element || element->GetMother() != element || element->GetType() != 0 ||
        element->GetID() != -1 || element->GetStreamerType() != -1 ||
        (children && children->GetEntries() != 0) || !element->GetClassName())
    {
        return {};
    }
    const std::string type = element->GetClassName();
    if (!IsContiguousVectorType(type))
    {
        return {};
    }
    const auto args = TemplateArguments(type);
    if (args.size() != 1 || !IsPrimitiveType(args.front()))
    {
        return {};
    }
    const auto value = PrimitiveBaseType(args.front());
    if (value == "bool" || value == "Bool_t" || value == "long" || value == "Long_t" ||
        value == "unsigned long" || value == "ULong_t")
    {
        return {};
    }
    return value;
}

RootPathChild DescribePhysicalBranch(TBranch& branch, const std::string& path)
{
    RootPathChild row;
    row.path = path;
    row.name = path.substr(path.find_last_of('/') + 1);
    auto* element = dynamic_cast<TBranchElement*>(&branch);
    const std::string class_name = element && element->GetClassName() ? element->GetClassName() : "";
    const std::string clones_name = element && element->GetClonesName() ? element->GetClonesName() : "";
    auto* leaves = branch.GetListOfLeaves();
    auto* branches = branch.GetListOfBranches();
    auto* leaf = leaves && leaves->GetEntries() == 1 ? dynamic_cast<TLeaf*>(leaves->At(0)) : nullptr;
    const auto* raw_leaf_type = leaf ? leaf->GetTypeName() : nullptr;
    const std::string leaf_type = raw_leaf_type ? raw_leaf_type : "";
    const bool has_children = branches && branches->GetEntries() > 0;
    if (class_name == "TClonesArray")
    {
        row.kind = "CONTAINER";
        row.root_type = clones_name.empty() ? class_name : class_name + "<" + clones_name + ">";
        row.is_container = true;
    }
    else if (!PhysicalPrimitiveVectorType(branch).empty())
    {
        row.kind = "CONTAINER";
        row.root_type = class_name;
        row.is_container = true;
        row.is_primitive = true;
    }
    else if (dynamic_cast<TLeafC*>(leaf) && !has_children)
    {
        row.kind = "STRING";
        row.root_type = leaf_type;
        row.is_string = true;
    }
    else if (leaf && rootlake::IsPrimitiveType(leaf_type) && !has_children)
    {
        row.is_container = !element && leaf->GetLeafCount() != nullptr;
        row.kind = row.is_container ? "CONTAINER" : "PRIMITIVE";
        row.root_type = leaf_type;
        row.is_primitive = true;
        row.is_fixed_array = leaf->GetLenStatic() > 1;
    }
    else if (!class_name.empty())
    {
        row.kind = "OBJECT";
        row.root_type = class_name;
    }
    else if (has_children)
    {
        row.kind = "OBJECT";
        row.root_type = leaf_type;
    }
    else
    {
        row.root_type = leaf_type;
        row.is_string = row.root_type == "TString" || row.root_type == "string";
        row.is_primitive = leaf && !leaf_type.empty() && !row.is_string;
        row.is_fixed_array = leaf && leaf->GetLenStatic() > 1;
        row.kind = row.is_string ? "STRING" : row.is_primitive ? "PRIMITIVE" : "UNKNOWN";
    }
    return row;
}

std::string PhysicalPrimitiveCollectionType(TBranch& branch)
{
    const auto row = DescribePhysicalBranch(branch, "");
    if (!row.is_container || !row.is_primitive || row.is_fixed_array)
    {
        return {};
    }
    return IsContiguousVectorType(row.root_type) ? ExtractInnerType(row.root_type) : row.root_type;
}

namespace
{

template <class Visitor>
TBranch* VisitPhysicalBranches(TObjArray* branches, const std::string& parent_path,
                               const std::string& parent_name, Visitor& visitor, int64_t depth = 1)
{
    for (int i = 0; branches && i < branches->GetEntries(); ++i)
    {
        auto* branch = dynamic_cast<TBranch*>(branches->At(i));
        if (!branch)
        {
            continue;
        }
        const auto* branch_name = branch->GetName();
        if (!branch_name || !*branch_name)
        {
            throw IOException("ROOT physical branch has no name below " + parent_path);
        }
        const auto component = PhysicalBranchComponent(branch_name, parent_name);
        if (component.empty())
        {
            continue;
        }
        const auto path = parent_path + "/" + component;
        if (visitor(*branch, parent_path, path, parent_name, depth))
        {
            return branch;
        }
        if (auto* nested = VisitPhysicalBranches(branch->GetListOfBranches(), path, branch_name, visitor, depth + 1))
        {
            return nested;
        }
    }
    return nullptr;
}


RootPhysicalMetadata DescribeTreeMetadata(TTree& tree, const std::string& path)
{
    RootPhysicalMetadata result;
    result.tree_name = path;
    if (auto* directory = tree.GetDirectory())
    {
        if (auto* key = directory->GetKey(tree.GetName()))
        {
            result.key_cycle = key->GetCycle();
        }
    }
    result.tree_entries = tree.GetEntries();
    auto* branches = tree.GetListOfBranches();
    result.top_level_branch_count = branches ? branches->GetEntries() : 0;
    result.compressed_bytes = tree.GetZipBytes();
    auto visitor = [&](TBranch&, const std::string&, const std::string&, const std::string&, int64_t depth)
    {
        result.max_branch_depth = std::max(result.max_branch_depth, depth);
        return false;
    };
    VisitPhysicalBranches(branches, "", "", visitor);
    return result;
}

RootPhysicalMetadata DescribeBranchMetadata(const RootPhysicalMetadata& tree, TBranch& branch,
                                            const std::string& parent, int64_t depth)
{
    auto result = tree;
    result.branch_name = branch.GetName();
    result.parent_branch = parent;
    if (auto* element = dynamic_cast<TBranchElement*>(&branch))
    {
        if (const auto* name = element->GetClassName())
        {
            result.branch_class = name;
        }
        if (const auto* name = element->GetClonesName())
        {
            result.clones_element_type = name;
        }
    }
    result.branch_depth = depth;
    result.branch_entries = branch.GetEntries();
    result.compressed_bytes = branch.GetZipBytes("*");
    auto* leaves = branch.GetListOfLeaves();
    result.leaf_count = leaves ? leaves->GetEntries() : 0;
    auto* children = branch.GetListOfBranches();
    result.has_subbranches = children && children->GetEntries() > 0;
    return result;
}

} // namespace

void CollectPhysicalBranches(TObjArray* branches, const std::string& parent_path, const std::string& parent_name,
                             const std::string& requested, bool& found, std::vector<RootPathChild>& rows,
                             const RootPhysicalMetadata* metadata)
{
    auto visitor = [&](TBranch& branch, const std::string& parent, const std::string& path,
                       const std::string& physical_parent, int64_t depth)
    {
        const bool descendant = path.size() > requested.size() &&
                                path.compare(0, requested.size(), requested) == 0 && path[requested.size()] == '/';
        if (parent == requested || (descendant && path.find('/', requested.size() + 1) == std::string::npos))
        {
            auto row = DescribePhysicalBranch(branch, path);
            if (metadata)
            {
                row.physical = DescribeBranchMetadata(*metadata, branch, physical_parent, depth);
            }
            rows.push_back(std::move(row));
        }
        if (descendant || path == requested)
        {
            found = true;
        }
        if (path == requested || requested == path + "/value")
        {
            const auto value_type = PhysicalPrimitiveCollectionType(branch);
            if (!value_type.empty())
            {
                found = true;
                if (path == requested && !metadata)
                {
                    RootPathChild value;
                    value.path = path + "/value";
                    value.name = "value";
                    value.kind = "PRIMITIVE";
                    value.root_type = value_type;
                    value.is_primitive = true;
                    rows.push_back(std::move(value));
                }
            }
        }
        return false;
    };
    VisitPhysicalBranches(branches, parent_path, parent_name, visitor);
}

TBranch* FindPhysicalTreeBranch(TObjArray* branches, const std::string& parent_path,
                                const std::string& parent_name, const std::string& requested)
{
    auto visitor = [&](TBranch&, const std::string&, const std::string& path, const std::string&, int64_t)
    {
        return path == requested;
    };
    return VisitPhysicalBranches(branches, parent_path, parent_name, visitor);
}

TBranch* ResolvePhysicalTreeBranch(TTree& tree, const std::vector<std::string>& fields)
{
    if (fields.empty())
    {
        return nullptr;
    }
    if (auto* branch = tree.GetBranch(JoinStrings(fields, ".").c_str()))
    {
        return branch;
    }
    return FindPhysicalTreeBranch(tree.GetListOfBranches(), "", "", "/" + JoinStrings(fields, "/"));
}

bool PathDescendsFrom(const std::string& requested, const std::string& parent)
{
    return requested.size() > parent.size() && requested.compare(0, parent.size(), parent) == 0 &&
           requested[parent.size()] == '/';
}

void AppendPhysicalKey(std::vector<RootPathChild>& rows, const std::string& path, const std::string& name,
                       const std::string& kind, const std::string& root_type)
{
    RootPathChild row;
    row.path = path;
    row.name = name;
    row.kind = kind;
    row.root_type = root_type;
    rows.push_back(std::move(row));
}

bool DescribePhysicalDirectory(TDirectory& directory, const std::string& directory_path,
                               const std::string& requested, std::vector<RootPathChild>& rows, bool physical_metadata)
{
    const bool directory_selected = requested == directory_path;
    bool tree_selected = false;
    bool branch_found = false;
    std::set<std::string> seen_keys;
    TIter next(directory.GetListOfKeys());
    while (auto* key = dynamic_cast<TKey*>(next()))
    {
        const std::string name = key->GetName();
        if (!seen_keys.insert(name).second)
        {
            continue;
        }
        const std::string path = directory_path == "/" ? "/" + name : directory_path + "/" + name;
        const std::string class_name = key->GetClassName();
        if (class_name == "TDirectoryFile" || class_name == "TDirectory")
        {
            if (directory_selected)
            {
                AppendPhysicalKey(rows, path, name, "OBJECT", class_name);
            }
            if (requested == path || PathDescendsFrom(requested, path))
            {
                auto* child = directory.GetDirectory(name.c_str());
                if (!child)
                {
                    throw IOException("Cannot open ROOT directory: " + path);
                }
                if (DescribePhysicalDirectory(*child, path, requested, rows, physical_metadata))
                {
                    return true;
                }
            }
            continue;
        }
        if (class_name != "TTree")
        {
            if (directory_selected)
            {
                AppendPhysicalKey(rows, path, name, "OBJECT", class_name);
            }
            continue;
        }
        if (directory_selected)
        {
            AppendPhysicalKey(rows, path, name, "TREE", "TTree");
            if (physical_metadata)
            {
                auto* tree = dynamic_cast<TTree*>(directory.Get(name.c_str()));
                if (!tree)
                {
                    throw IOException("Cannot read TTree metadata for " + path);
                }
                rows.back().physical = DescribeTreeMetadata(*tree, path);
            }
            continue;
        }
        if (requested != path && !PathDescendsFrom(requested, path))
        {
            continue;
        }
        tree_selected = true;
        auto* tree = dynamic_cast<TTree*>(directory.Get(name.c_str()));
        if (!tree)
        {
            throw IOException("Cannot read TTree metadata for " + path);
        }
        if (requested == path)
        {
            branch_found = true;
        }
        std::optional<RootPhysicalMetadata> metadata;
        if (physical_metadata)
        {
            metadata = DescribeTreeMetadata(*tree, path);
        }
        CollectPhysicalBranches(tree->GetListOfBranches(), path, "", requested, branch_found, rows,
                                metadata ? &*metadata : nullptr);
    }
    if (tree_selected && !branch_found)
    {
        throw InvalidInputException("ROOT physical branch not found: " + requested);
    }
    return directory_selected || tree_selected;
}

bool DescribePhysicalPath(TFile& file, const std::string& requested, std::vector<RootPathChild>& rows,
                          bool physical_metadata)
{
    return DescribePhysicalDirectory(file, "/", requested, rows, physical_metadata);
}

TTree* FindPhysicalPathTree(TFile& file, const std::string& logical_path, std::string& tree_path,
                            std::vector<std::string>& fields)
{
    auto parsed = ParsePathPrefix(logical_path);
    tree_path = std::move(parsed.root_class);
    fields = std::move(parsed.fields);
    if (tree_path.empty())
    {
        return nullptr;
    }
    auto* tree = dynamic_cast<TTree*>(file.Get(tree_path.c_str()));
    while (!tree && !fields.empty())
    {
        tree_path += "/" + fields.front();
        fields.erase(fields.begin());
        tree = dynamic_cast<TTree*>(file.Get(tree_path.c_str()));
    }
    if (!tree)
    {
        tree_path.clear();
        fields.clear();
    }
    return tree;
}

} // namespace duckdb::rootlake
