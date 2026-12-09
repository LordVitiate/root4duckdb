#ifndef ROOT4DUCKDB_READER_ROOT_BRANCH_RESOLVER_HPP
#define ROOT4DUCKDB_READER_ROOT_BRANCH_RESOLVER_HPP

#include "root4duckdb/reader/root_semantic_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

class TBranch;
class TClass;
class TFile;
class TTree;

namespace duckdb::rootlake
{

bool DescribePhysicalPath(TFile& file, const std::string& requested, std::vector<RootPathChild>& rows,
                          bool physical_metadata = false);
TTree* FindPhysicalPathTree(TFile& file, const std::string& logical_path, std::string& tree_path,
                            std::vector<std::string>& fields);
bool HasSemanticObjectTreePath(TFile& file, const std::string& root_class);
std::string PhysicalPrimitiveVectorType(TBranch& branch);
std::string PhysicalPrimitiveCollectionType(TBranch& branch);
TBranch* ResolvePhysicalTreeBranch(TTree& tree, const std::vector<std::string>& fields);
uint64_t PhysicalScalarBranchEntries(const std::vector<TBranch*>& branches);

struct ResolvedRootPath
{
    ParsedPath path;
    std::vector<PathLevel> levels;
    TTree* tree = nullptr;
    TBranch* object_branch = nullptr;
    TBranch* physical_branch = nullptr;
    TClass* root_class = nullptr;
    std::string physical_mode;
};

ResolvedRootPath ResolveRootPath(TFile& file, const std::string& path, const std::string& requested_tree = {});

TTree* FindTree(TFile& file, const std::string& tree_name, const std::string& root_class);
TBranch* FindObjectBranch(TTree& tree, const std::string& root_class);
void CollectBranchTree(TBranch* branch, std::vector<TBranch*>& out);
bool BranchNameEndsWithToken(const std::string& name, const std::string& token);
bool ContainsTokensInOrder(const std::string& name, const std::vector<std::string>& tokens);
TBranch* FindPhysicalBranch(TBranch* object_branch, const std::vector<std::string>& fields);
bool HasPersistentBaskets(TBranch* branch);
PhysicalBranchResolution ResolvePhysicalBranch(TBranch* object_branch, const std::vector<std::string>& fields);
std::string SchemaFingerprint(const std::string& root_class, const std::vector<PathLevel>& levels);

} // namespace duckdb::rootlake

#endif
