#ifndef ROOT4DUCKDB_CORE_ROOT_ENTRY_INTERVALS_HPP
#define ROOT4DUCKDB_CORE_ROOT_ENTRY_INTERVALS_HPP

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb
{
struct TableFunctionBindInput;

namespace rootlake
{

struct EntryInterval
{
    uint64_t begin = 0;
    uint64_t end = 0;
};

using EntrySelectionMap = std::unordered_map<std::string, std::vector<EntryInterval>>;

void NormalizeIntervals(std::vector<EntryInterval>& intervals);
std::vector<EntryInterval> IntersectIntervals(const std::vector<EntryInterval>& left,
                                              const std::vector<EntryInterval>& right);
std::vector<EntryInterval>::const_iterator FirstOverlappingInterval(const std::vector<EntryInterval>& intervals,
                                                                    uint64_t entry);
uint64_t NextSelectedEntry(const std::vector<EntryInterval>& intervals, uint64_t entry, uint64_t end);
uint64_t NextSelectedEntry(const std::vector<EntryInterval>* local, const std::vector<EntryInterval>* global,
                           uint64_t entry, uint64_t end, uint64_t offset = 0);
void ParseEntrySelection(EntrySelectionMap& sources, bool& active, const std::string& raw_json);
void ParseEntrySelectionOptions(const TableFunctionBindInput& input, EntrySelectionMap& sources, bool& active);

} // namespace rootlake
} // namespace duckdb

#endif
