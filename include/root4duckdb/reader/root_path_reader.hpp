#ifndef ROOT4DUCKDB_READER_ROOT_PATH_READER_HPP
#define ROOT4DUCKDB_READER_ROOT_PATH_READER_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_access_options.hpp"
#include "root4duckdb/reader/root_path_read_result.hpp"
#include "root4duckdb/reader/root_path_reader_start_result.hpp"
#include "root4duckdb/serialized/root_serialized_reader.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb::rootlake
{

struct ReadResult;
struct RootAtomicTimingStage;

/// Origin of a numeric page returned by the common path reader.
enum class RootNumericPageSource : uint8_t
{
    NONE = 0,
    SERIALIZED = 1,
    OBJECT = 2
};

/// A single entry-start decision for the indexed numeric dataset reader.
enum class RootNumericEntryRoute : uint8_t
{
    NONE = 0,
    SERIALIZED_VALUES = 1,
    SERIALIZED_PAGE = 2,
    OBJECT_PAGE = 3
};

struct RootNumericReadOptions
{
    bool include_indices = true;
    const SelectionSpanSet* selection = nullptr;
};

struct RootNumericEntryStartResult
{
    RootNumericEntryRoute route = RootNumericEntryRoute::NONE;
    bool attempt_decoded = false;
    bool fallback_activated = false;
};

class RootPathReader
{
  public:
    /// @name Ownership
    /// @{
    RootPathReader();
    ~RootPathReader();
    RootPathReader(const RootPathReader&) = delete;
    RootPathReader& operator=(const RootPathReader&) = delete;
    RootPathReader(RootPathReader&&) noexcept;
    RootPathReader& operator=(RootPathReader&&) noexcept;
    /// @}

    /// @name Serialized-first pipeline
    /// @{
    void Resolve(const ResolvedRootPath& resolved);
    /// Adopt an already validated semantic path for compatibility traversal.
    /// Direct scans can reuse this reader without re-planning serialized access.
    void BindObjectPath(std::vector<PathLevel> levels_p);
    RootPathReaderStartResult StartSerialized(RootPathReaderOptions options_p, std::string rejection_reason = {});
    void SetSerializedBasketCache(std::shared_ptr<SerializedBasketCache> cache);
    void SetPhysicalSectionMap(const std::string& section_map);
    // Reuse the physical basket cache across paths within one ROOT worker/file.
    void AttachSharedBasketCache(std::unordered_map<TBranch*, std::shared_ptr<SerializedBasketCache>>& caches,
                                 RootAtomicTimingStage* load_timing = nullptr);
    /// Page-oriented compatibility traversal owned by the resolved path.
    void BeginObjectEntry(void* object, int64_t entry_id);
    bool ReadObjectPage(idx_t maximum_rows, ReadResult& result);
    [[nodiscard]] bool HasObjectPage() const noexcept;
    void EndObjectEntry() noexcept;
    RootPathReadResult TryReadSerialized(uint64_t entry, RootEntryReader* object_entry,
                                         RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                                         bool collect_indices = true, const SelectionSpanSet* selection = nullptr);
    /// Choose serialized pages, serialized values, or object pages once per entry.
    RootNumericEntryStartResult BeginNumericEntry(uint64_t entry, RootEntryReader* object_entry, int64_t entry_id,
                                                  RootNumericBuffer& values,
                                                  std::vector<int32_t>& flat_indices,
                                                  RootNumericReadOptions read_options = {});
    RootNumericPageSource ReadNumericPage(idx_t rows, RootNumericBuffer& values,
                                          std::vector<int32_t>& flat_indices,
                                          RootNumericReadOptions read_options = {});
    [[nodiscard]] bool HasNumericPage() const noexcept;
    void EndNumericPage() noexcept;
    void Reset();
    /// @}

    /// @name Reader state
    /// @{
    bool SerializedActive() const;
    uint32_t ValidationRemaining() const;
    idx_t IndexDepth() const;
    const ParsedPath& Path() const;
    const std::vector<PathLevel>& Levels() const;
    TBranch* PhysicalBranch() const;
    const std::string& PhysicalMode() const;
    const SerializedReadPlan& SerializedPlan() const;
    const SerializedReadCounters& SerializedCounters() const;
    bool CurrentBasketInfo(SerializedBasketInfo& info) const;
    /// @}

  private:
    void CollectTypedFlat(void* object, RootNumericBuffer& values,
                          std::vector<int32_t>& flat_indices, const SelectionSpanSet* selection = nullptr) const;
    struct ObjectCursorState;
    bool BindIsolatedValidationReader(std::string& failure_reason);
    bool ActivateFallback(const std::string& reason);
    RootPathReadResult BeginSerializedPage(uint64_t entry, const SelectionSpanSet* selection);

    TTree* tree = nullptr;
    ParsedPath path;
    std::vector<PathLevel> levels;
    TBranch* physical_branch = nullptr;
    std::string physical_mode;
    idx_t index_depth = 0;
    RootPathReaderOptions options;
    SerializedReadPlan serialized_plan;
    std::shared_ptr<SerializedBasketCache> serialized_basket_cache;
    SerializedBasketReader serialized_reader;
    std::unique_ptr<TFile> validation_file;
    // A heap-held state preserves cursor level references across move operations.
    std::unique_ptr<ObjectCursorState> object_cursor_state;
    RootObjectReader validation_reader;
    bool serialized_active = false;
    bool object_fallback_available = false;
    bool fallback_recorded = false;
    uint32_t validation_remaining = 0;
};

} // namespace duckdb::rootlake

#endif
