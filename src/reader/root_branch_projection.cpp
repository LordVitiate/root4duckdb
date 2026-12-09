#include "root4duckdb/core/root_headers.hpp"

#include "root4duckdb/reader/root_branch_projection.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"

#include <algorithm>
#include <limits>
#include <set>

namespace duckdb::rootlake
{

bool SupportsRootAsyncPrefetch(const TFile* file)
{
    if (!file)
    {
        return false;
    }
    const std::string type = file->ClassName();
    return type == "TNetXNGFile" || type == "TNetFile" || type == "TWebFile";
}

BranchProjectionResult ApplyBranchProjection(TTree* tree, const std::vector<TBranch*>& input, uint64_t cache_bytes,
                                             uint64_t entry_begin, uint64_t entry_end)
{
    BranchProjectionResult result;
    if (!tree)
    {
        result.reason = "missing TTree";
        return result;
    }
    std::vector<TBranch*> branches;
    std::set<TBranch*> seen;
    for (auto* branch : input)
    {
        if (!branch || !seen.insert(branch).second)
        {
            continue;
        }
        if (branch->GetTree() != tree)
        {
            result.reason = "physical branches belong to different TTrees";
            return result;
        }
        // A selected ancestor with persistent children is not a self-contained
        // byte stream. Keep the universal branch set in that case.
        if (branch->GetListOfBranches() && branch->GetListOfBranches()->GetEntries() > 0)
        {
            result.reason = "physical ancestor still has persistent child branches";
            return result;
        }
        branches.push_back(branch);
    }
    if (branches.empty())
    {
        result.reason = "no self-contained physical branches";
        return result;
    }
    tree->SetBranchStatus("*", 0);
    const auto cache_size = static_cast<Long64_t>(
        std::min<uint64_t>(cache_bytes, static_cast<uint64_t>(std::numeric_limits<Long64_t>::max())));
    tree->SetCacheSize(cache_size);
    for (auto* branch : branches)
    {
        tree->SetBranchStatus(branch->GetName(), 1);
        if (cache_bytes)
        {
            tree->AddBranchToCache(branch, true);
        }
        result.branches.emplace_back(branch->GetName());
    }
    if (cache_bytes)
    {
        const auto total_entries = static_cast<uint64_t>(std::max<Long64_t>(0, tree->GetEntries()));
        const auto begin = std::min(entry_begin, total_entries);
        const auto end = std::min(entry_end, total_entries);
        if (begin < end)
        {
            tree->SetCacheEntryRange(static_cast<Long64_t>(begin), static_cast<Long64_t>(end));
        }
        tree->StopCacheLearningPhase();
        RootBasketPrefetchQueue::EnableSequentialCache(tree);
    }
    result.applied = true;
    return result;
}

void EnableAllBranches(TTree* tree, uint64_t cache_bytes)
{
    if (!tree)
    {
        return;
    }
    tree->SetBranchStatus("*", 1);
    const auto cache_size = static_cast<Long64_t>(
        std::min<uint64_t>(cache_bytes, static_cast<uint64_t>(std::numeric_limits<Long64_t>::max())));
    if (!cache_size)
    {
        auto* file = tree->GetCurrentFile();
        if (file && dynamic_cast<TTreeCache*>(file->GetCacheRead(tree)))
        {
            tree->SetCacheSize(0);
        }
        return;
    }
    tree->SetCacheSize(0);
    tree->SetCacheSize(cache_size);
    RootBasketPrefetchQueue::EnableSequentialCache(tree);
}

} // namespace duckdb::rootlake
