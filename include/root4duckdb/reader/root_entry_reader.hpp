#ifndef ROOT4DUCKDB_READER_ROOT_ENTRY_READER_HPP
#define ROOT4DUCKDB_READER_ROOT_ENTRY_READER_HPP

#include "root4duckdb/reader/root_object_reader.hpp"

namespace duckdb::rootlake
{

/// Caches one object load shared by all projected paths for an entry.
class RootEntryReader
{
  public:
    /// Creates an entry cache over an already bound object reader.
    explicit RootEntryReader(RootObjectReader& reader_p);
    RootEntryReader(const RootEntryReader&) = delete;
    RootEntryReader& operator=(const RootEntryReader&) = delete;
    RootEntryReader(RootEntryReader&&) = delete;
    RootEntryReader& operator=(RootEntryReader&&) = delete;

    /// @name Entry lifecycle
    /// @{
    void Begin(uint64_t entry_p);
    void* Read();
    /// Reads the cached entry from an address-isolated object source.
    void* ReadFrom(RootObjectReader& source);
    void Invalidate();
    uint64_t LoadCount() const;
    /// @}

  private:
    RootObjectReader& reader;
    uint64_t entry = 0;
    void* object = nullptr;
    RootObjectReader* loaded_source = nullptr;
    bool loaded = false;
    uint64_t load_count = 0;
};

} // namespace duckdb::rootlake

#endif
