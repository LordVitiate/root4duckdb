#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"
#include "root4duckdb/reader/root_branch_projection.hpp"

#include "duckdb/common/exception.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#if defined(__linux__)
#include <fcntl.h>
#include <sys/types.h>
#endif

namespace duckdb::rootlake
{

namespace
{

constexpr uint64_t kEntryWindowBytes = 48ULL * 1024 * 1024;

uint64_t SaturatingAdd(uint64_t a, uint64_t b)
{
    return b > std::numeric_limits<uint64_t>::max() - a ? std::numeric_limits<uint64_t>::max() : a + b;
}

} // namespace

bool RootBasketPrefetchQueue::Supports(TFile* file, bool sparse)
{
    if (SupportsRootAsyncPrefetch(file))
    {
        return true;
    }
#if defined(__linux__)
    return sparse && file && std::string(file->ClassName()) == "TFile" &&
           file->GetFd() >= 0 && !file->IsArchive();
#else
    (void)sparse;
    return false;
#endif
}

RootBasketPrefetchQueue::RootBasketPrefetchQueue(TFile* file, TTree* tree_p, bool sparse) : tree(tree_p)
{
    if (!tree || !Supports(file, sparse))
    {
        return;
    }
    tree->SetCacheSize(0);
    if (SupportsRootAsyncPrefetch(file))
    {
        cache = new TFileCacheRead(file, 4 * 1024 * 1024, tree);
        cache->SetEnablePrefetching(true);
    }
    else
    {
        local_fd = file->GetFd();
    }
}

bool RootBasketPrefetchQueue::Enabled() const
{
    return cache != nullptr || local_fd >= 0;
}

void RootBasketPrefetchQueue::ResetWindow(uint64_t window)
{
    if (!cache)
    {
        return;
    }
    if (window % 2)
    {
        cache->SecondPrefetch(0, 0);
    }
    else
    {
        cache->Prefetch(0, 0);
    }
}

uint32_t RootBasketPrefetchQueue::AddBasket(uint64_t window, TBranch* branch, uint32_t basket_id)
{
    if (!Enabled() || !branch)
    {
        return 0;
    }
    if (basket_id >= static_cast<uint32_t>(branch->GetMaxBaskets()))
    {
        throw IOException("ROOT prefetch basket number exceeds branch metadata");
    }
    const auto* sizes = branch->GetBasketBytes();
    if (!sizes)
    {
        throw IOException("ROOT physical branch has no basket sizes for prefetch");
    }
    const auto pos = branch->GetBasketSeek(static_cast<Int_t>(basket_id));
    const auto len = sizes[basket_id];
    if (pos <= 0 || len <= 0)
    {
        return 0;
    }
    if (!cache)
    {
#if defined(__linux__)
        const auto max_offset = static_cast<uint64_t>(std::numeric_limits<off_t>::max());
        if (static_cast<uint64_t>(len) <= max_offset &&
            static_cast<uint64_t>(pos) <= max_offset - static_cast<uint64_t>(len) &&
            posix_fadvise(local_fd, static_cast<off_t>(pos), static_cast<off_t>(len), POSIX_FADV_WILLNEED) == 0)
        {
            return static_cast<uint32_t>(len);
        }
#endif
        return 0;
    }
    if (window % 2)
    {
        cache->SecondPrefetch(pos, len);
    }
    else
    {
        cache->Prefetch(pos, len);
    }
    return static_cast<uint32_t>(len);
}

void RootBasketPrefetchQueue::StartEntries(uint64_t begin, uint64_t end, const std::vector<TBranch*>& branches,
                                           const std::vector<EntryInterval>* local,
                                           const std::vector<EntryInterval>* global)
{
    std::vector<RootPrefetchBasket> selected;
    if (Enabled() && begin < end)
    {
        std::set<TBranch*> seen;
        for (auto* branch : branches)
        {
            if (!branch || !seen.insert(branch).second)
            {
                continue;
            }
            if (branch->GetTree() != tree)
            {
                throw IOException("ROOT prefetch branch belongs to another TTree");
            }
            auto* entries = branch->GetBasketEntry();
            auto* sizes = branch->GetBasketBytes();
            if (!entries || !sizes)
            {
                continue;
            }
            const auto count = static_cast<uint32_t>(std::max(0, branch->GetMaxBaskets()));
            std::vector<std::pair<uint32_t, uint64_t>> valid;
            for (uint32_t i = 0; i < count; ++i)
            {
                if (branch->GetBasketSeek(static_cast<Int_t>(i)) > 0 && sizes[i] > 0 && entries[i] >= 0)
                {
                    valid.emplace_back(i, static_cast<uint64_t>(entries[i]));
                }
            }
            for (size_t i = 0; i < valid.size(); ++i)
            {
                const auto entry_end = i + 1 < valid.size()
                                           ? valid[i + 1].second
                                           : static_cast<uint64_t>(std::max<Long64_t>(0, tree->GetEntries()));
                if (valid[i].second < end && entry_end > begin)
                {
                    selected.push_back({branch, valid[i].first, valid[i].second, entry_end});
                }
            }
        }
    }
    StartEntries(begin, end, std::move(selected), local, global);
}

void RootBasketPrefetchQueue::StartEntries(uint64_t begin, uint64_t end, std::vector<RootPrefetchBasket> selected,
                                           const std::vector<EntryInterval>* local,
                                           const std::vector<EntryInterval>* global)
{
    baskets.clear();
    windows.clear();
    first_entry = begin;
    last_entry = end;
    active_window = 0;
    if (!Enabled() || begin >= end)
    {
        return;
    }
    std::unordered_map<TBranch*, std::unordered_set<uint32_t>> seen;
    std::vector<RootPrefetchBasket> candidates;
    for (auto basket : selected)
    {
        const auto basket_end = std::min(end, basket.entry_end);
        const auto basket_begin = std::max(begin, basket.entry_begin);
        if (!basket.branch || basket_begin >= basket_end)
        {
            continue;
        }
        if (basket.branch->GetTree() != tree)
        {
            throw IOException("ROOT prefetch basket belongs to another TTree");
        }
        const auto* sizes = basket.branch->GetBasketBytes();
        if (!sizes || basket.branch->GetMaxBaskets() <= 0 ||
            basket.basket_id >= static_cast<uint32_t>(basket.branch->GetMaxBaskets()))
        {
            throw IOException("ROOT prefetch basket metadata is invalid");
        }
        basket.entry_begin = NextSelectedEntry(local, global, basket_begin, basket_end);
        const auto bytes = sizes[basket.basket_id];
        if (basket.entry_begin >= basket_end || bytes <= 0 ||
            basket.branch->GetBasketSeek(static_cast<Int_t>(basket.basket_id)) <= 0 ||
            static_cast<uint64_t>(bytes) > kEntryWindowBytes ||
            !seen[basket.branch].insert(basket.basket_id).second)
        {
            continue;
        }
        candidates.push_back(basket);
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const RootPrefetchBasket& a, const RootPrefetchBasket& b)
                     {
                         return a.entry_begin < b.entry_begin;
                     });
    uint64_t window_bytes = 0;
    for (const auto& basket : candidates)
    {
        const auto bytes = static_cast<uint64_t>(basket.branch->GetBasketBytes()[basket.basket_id]);
        if (windows.empty() ||
            (bytes > kEntryWindowBytes - window_bytes && basket.entry_begin != baskets.back().entry_begin))
        {
            windows.push_back(baskets.size());
            window_bytes = 0;
        }
        if (bytes > kEntryWindowBytes - window_bytes)
        {
            continue;
        }
        baskets.push_back(basket);
        window_bytes += bytes;
    }
    planned_baskets = SaturatingAdd(planned_baskets, baskets.size());
    QueueEntryWindow(0);
    QueueEntryWindow(1);
}

bool RootBasketPrefetchQueue::AdvanceEntry(uint64_t entry)
{
    if (windows.empty() || entry < first_entry || entry >= last_entry)
    {
        return false;
    }
    auto window = active_window;
    while (window + 1 < windows.size() && baskets[windows[window + 1]].entry_begin <= entry)
    {
        ++window;
    }
    if (window == active_window)
    {
        return false;
    }
    if (window > active_window + 1)
    {
        QueueEntryWindow(window);
    }
    QueueEntryWindow(window + 1);
    active_window = window;
    return true;
}

uint64_t RootBasketPrefetchQueue::PlannedBaskets() const
{
    return planned_baskets;
}

uint64_t RootBasketPrefetchQueue::PrefetchedBaskets() const
{
    return prefetched_baskets;
}

uint64_t RootBasketPrefetchQueue::PrefetchedBytes() const
{
    return prefetched_bytes;
}

void RootBasketPrefetchQueue::EnableSequentialCache(TTree* tree)
{
    if (!tree || !SupportsRootAsyncPrefetch(tree->GetCurrentFile()))
    {
        return;
    }
    if (auto* cache = tree->GetCurrentFile()->GetCacheRead(tree))
    {
        cache->SetEnablePrefetching(true);
    }
}

void RootBasketPrefetchQueue::QueueEntryWindow(uint64_t window)
{
    if (!Enabled() || window >= windows.size())
    {
        return;
    }
    ResetWindow(window);
    const auto begin = windows[window];
    const auto end = window + 1 < windows.size() ? windows[window + 1] : baskets.size();
    for (auto index = begin; index < end; ++index)
    {
        const auto& basket = baskets[index];
        const auto bytes = AddBasket(window, basket.branch, basket.basket_id);
        if (bytes)
        {
            prefetched_baskets = SaturatingAdd(prefetched_baskets, 1);
            prefetched_bytes = SaturatingAdd(prefetched_bytes, bytes);
        }
    }
}

} // namespace duckdb::rootlake
