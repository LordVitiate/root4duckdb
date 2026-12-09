#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_headers.hpp"

namespace duckdb::rootlake
{

RootEntryReader::RootEntryReader(RootObjectReader& reader_p) : reader(reader_p)
{
}

void RootEntryReader::Begin(uint64_t entry_p)
{
    entry = entry_p;
    object = nullptr;
    loaded_source = nullptr;
    loaded = false;
}

void* RootEntryReader::Read()
{
    return ReadFrom(reader);
}

void* RootEntryReader::ReadFrom(RootObjectReader& source)
{
    if (!loaded || loaded_source != &source)
    {
        object = source.Read(entry);
        loaded_source = &source;
        loaded = true;
        ++load_count;
    }
    return object;
}

void RootEntryReader::Invalidate()
{
    object = nullptr;
    loaded_source = nullptr;
    loaded = false;
}

uint64_t RootEntryReader::LoadCount() const
{
    return load_count;
}

} // namespace duckdb::rootlake
