#ifndef ROOT4DUCKDB_READER_ROOT_BASKET_PREFETCH_HPP
#define ROOT4DUCKDB_READER_ROOT_BASKET_PREFETCH_HPP

#include "root4duckdb/core/root_entry_intervals.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

class TBranch;
class TFile;
class TFileCacheRead;
class TTree;

namespace duckdb::rootlake
{

struct RootPrefetchBasket
{
    TBranch* branch = nullptr;
    uint32_t basket_id = 0;
    uint64_t entry_begin = 0;
    uint64_t entry_end = 0;
};

class RootBasketPrefetchQueue final
{
  public:
    RootBasketPrefetchQueue(TFile* file, TTree* tree, bool sparse = false);
    static bool Supports(TFile* file, bool sparse = false);
    bool Enabled() const;
    void StartEntries(uint64_t begin, uint64_t end, const std::vector<TBranch*>& branches,
                      const std::vector<EntryInterval>* local = nullptr,
                      const std::vector<EntryInterval>* global = nullptr);
    void StartEntries(uint64_t begin, uint64_t end, std::vector<RootPrefetchBasket> selected,
                      const std::vector<EntryInterval>* local = nullptr,
                      const std::vector<EntryInterval>* global = nullptr);
    bool AdvanceEntry(uint64_t entry);
    uint64_t PlannedBaskets() const;
    uint64_t PrefetchedBaskets() const;
    uint64_t PrefetchedBytes() const;
    static void EnableSequentialCache(TTree* tree);

  private:
    void ResetWindow(uint64_t window);
    uint32_t AddBasket(uint64_t window, TBranch* branch, uint32_t basket_id);
    void QueueEntryWindow(uint64_t window);
    TFileCacheRead* cache = nullptr;
    TTree* tree = nullptr;
    std::vector<RootPrefetchBasket> baskets;
    std::vector<std::size_t> windows;
    int local_fd = -1;
    uint64_t first_entry = 0;
    uint64_t last_entry = 0;
    uint64_t planned_baskets = 0;
    uint64_t active_window = 0;
    uint64_t prefetched_baskets = 0;
    uint64_t prefetched_bytes = 0;
};

} // namespace duckdb::rootlake

#endif
