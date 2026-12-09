#ifndef ROOT4DUCKDB_READER_ROOT_OBJECT_CONTEXT_HPP
#define ROOT4DUCKDB_READER_ROOT_OBJECT_CONTEXT_HPP

#include "root4duckdb/reader/root_semantic_types.hpp"

#include <memory>

class TFile;
class TTree;

namespace duckdb::rootlake
{

enum class RootDictionaryCleanupMode : uint8_t
{
    FULL = 0,
    DESTRUCT_ONLY = 1,
    RETAIN = 2
};

/// Parses the object cleanup policy used by PHAST dictionaries.
RootDictionaryCleanupMode
ParseDictionaryCleanupMode(std::string mode,
                           RootDictionaryCleanupMode automatic_mode = RootDictionaryCleanupMode::FULL);

/// Owns one dictionary-created ROOT object and its branch address.
class RootObjectContext
{
  public:
    /// @name Ownership
    /// @{
    RootObjectContext();
    RootObjectContext(const RootObjectContext&) = delete;
    RootObjectContext& operator=(const RootObjectContext&) = delete;
    RootObjectContext(RootObjectContext&& other) = delete;
    RootObjectContext& operator=(RootObjectContext&& other) = delete;
    ~RootObjectContext() noexcept;
    /// @}

    /// @name Object access
    /// @{
    void Bind(TTree* tree_p, TBranch* branch_p, TClass* root_class_p,
              RootDictionaryCleanupMode cleanup_mode_p = RootDictionaryCleanupMode::FULL,
              std::string class_name_p = {});
    void* Read(uint64_t entry);
    void* CurrentObject() const;
    void Reset() noexcept;
    bool IsBound() const noexcept;
    TTree* Tree() const noexcept;
    TBranch* Branch() const noexcept;
    TClass* Class() const noexcept;
    /// @}

  private:
    TTree* tree = nullptr;
    TBranch* branch = nullptr;
    TClass* root_class = nullptr;
    void* owned_object = nullptr;
    // ROOT stores the address of this slot in TBranch. RootObjectContext is
    // deliberately immovable so that the slot address stays stable.
    void* address_slot = nullptr;
    RootDictionaryCleanupMode cleanup_mode = RootDictionaryCleanupMode::FULL;
    std::string class_name;
};

} // namespace duckdb::rootlake

#endif
