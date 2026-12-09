#ifndef ROOT4DUCKDB_READER_ROOT_OBJECT_READER_HPP
#define ROOT4DUCKDB_READER_ROOT_OBJECT_READER_HPP

#include "root4duckdb/reader/root_object_context.hpp"

#include <functional>
#include <memory>
#include <optional>

class TFile;
class TTree;

namespace duckdb::rootlake
{

/// Materializes top-level ROOT objects through TTree::GetEntry.
class RootObjectReader
{
  public:
    /// @name Ownership
    /// @{
    RootObjectReader();
    ~RootObjectReader() noexcept;
    RootObjectReader(const RootObjectReader&) = delete;
    RootObjectReader& operator=(const RootObjectReader&) = delete;
    RootObjectReader(RootObjectReader&&) noexcept;
    RootObjectReader& operator=(RootObjectReader&&) noexcept;
    /// @}

    /// @name Reader lifecycle
    /// @{
    void Bind(TFile& file, const std::string& tree_name, const std::string& root_class_name,
              RootDictionaryCleanupMode cleanup_mode = RootDictionaryCleanupMode::FULL);
    void Reset() noexcept;
    void* Read(uint64_t entry);
    /// @}

    /// @name Bound ROOT state
    /// @{
    bool IsBound() const;
    TFile* File() const;
    TTree* Tree() const;
    TBranch* ObjectBranch() const;
    TClass* RootClass() const;
    void* CurrentObject() const;
    /// @}

  private:
    std::optional<std::reference_wrapper<TFile>> file;
    // A stable heap address is part of the branch-address contract. Moving a
    // RootObjectReader transfers ownership without relocating that address.
    std::unique_ptr<RootObjectContext> context;
};


} // namespace duckdb::rootlake

#endif
