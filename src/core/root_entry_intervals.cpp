#include "root4duckdb/core/root_entry_intervals.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/function/table_function.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <limits>

#include <nlohmann/json.hpp>

namespace duckdb::rootlake
{

static uint64_t CheckedSelectionInteger(const nlohmann::json& value)
{
    if (value.is_number_unsigned())
    {
        return value.get<uint64_t>();
    }
    if (value.is_number_integer())
    {
        const auto number = value.get<int64_t>();
        if (number >= 0)
        {
            return static_cast<uint64_t>(number);
        }
    }
    throw InvalidInputException("entry_selection requires nonnegative integer coordinates");
}

void NormalizeIntervals(std::vector<EntryInterval>& intervals)
{
    std::sort(intervals.begin(), intervals.end(),
              [](const EntryInterval& left, const EntryInterval& right)
              {
                  return left.begin < right.begin || (left.begin == right.begin && left.end < right.end);
              });
    std::vector<EntryInterval> merged;
    for (const auto& interval : intervals)
    {
        if (interval.begin >= interval.end)
        {
            continue;
        }
        if (!merged.empty() && interval.begin <= merged.back().end)
        {
            merged.back().end = std::max(merged.back().end, interval.end);
        }
        else
        {
            merged.push_back(interval);
        }
    }
    intervals.swap(merged);
}

void ParseEntrySelection(EntrySelectionMap& sources, bool& active, const std::string& raw_json)
{
    if (raw_json.empty())
    {
        return;
    }
    const auto json = nlohmann::json::parse(raw_json);
    if (!json.is_object())
    {
        throw InvalidInputException("entry_selection must be a JSON object keyed by source identity");
    }
    active = true;
    for (auto it = json.begin(); it != json.end(); ++it)
    {
        const auto source_id = it.key();
        const auto& selection = it.value();
        if (!selection.is_object())
        {
            throw InvalidInputException("entry_selection source value must be an object");
        }
        auto& intervals = sources[source_id];
        if (selection.contains("ranges"))
        {
            if (!selection["ranges"].is_array())
            {
                throw InvalidInputException("entry_selection.ranges must be an array");
            }
            for (const auto& range : selection["ranges"])
            {
                if (!range.is_array() || range.size() != 2)
                {
                    throw InvalidInputException("entry_selection range must be [begin,end)");
                }
                intervals.push_back({CheckedSelectionInteger(range[0]), CheckedSelectionInteger(range[1])});
            }
        }
        if (selection.contains("entries"))
        {
            if (!selection["entries"].is_array())
            {
                throw InvalidInputException("entry_selection.entries must be an array");
            }
            for (const auto& entry : selection["entries"])
            {
                const auto value = CheckedSelectionInteger(entry);
                if (value == std::numeric_limits<uint64_t>::max())
                {
                    throw InvalidInputException("entry_selection entry is too large");
                }
                intervals.push_back({value, value + 1});
            }
        }
        if (selection.contains("entries_delta"))
        {
            const auto& encoded = selection["entries_delta"];
            if (!encoded.is_object() || !encoded.contains("base") || !encoded.contains("deltas") ||
                !encoded["deltas"].is_array())
            {
                throw InvalidInputException("entry_selection.entries_delta must contain base and deltas[]");
            }
            auto value = CheckedSelectionInteger(encoded["base"]);
            if (value == std::numeric_limits<uint64_t>::max())
            {
                throw InvalidInputException("entry_selection delta base is too large");
            }
            intervals.push_back({value, value + 1});
            for (const auto& delta_json : encoded["deltas"])
            {
                const auto delta = CheckedSelectionInteger(delta_json);
                if (delta == 0 || value > std::numeric_limits<uint64_t>::max() - delta)
                {
                    throw InvalidInputException("entry_selection deltas must be positive and non-overflowing");
                }
                value += delta;
                if (value == std::numeric_limits<uint64_t>::max())
                {
                    throw InvalidInputException("entry_selection delta entry is too large");
                }
                intervals.push_back({value, value + 1});
            }
        }
        NormalizeIntervals(intervals);
    }
}

std::vector<EntryInterval> IntersectIntervals(const std::vector<EntryInterval>& left,
                                              const std::vector<EntryInterval>& right)
{
    std::vector<EntryInterval> result;
    size_t i = 0;
    size_t j = 0;
    while (i < left.size() && j < right.size())
    {
        const uint64_t begin = std::max(left[i].begin, right[j].begin);
        const uint64_t end = std::min(left[i].end, right[j].end);
        if (begin < end)
        {
            result.push_back({begin, end});
        }
        if (left[i].end < right[j].end)
        {
            ++i;
        }
        else
        {
            ++j;
        }
    }
    return result;
}

std::vector<EntryInterval>::const_iterator FirstOverlappingInterval(const std::vector<EntryInterval>& intervals,
                                                                    uint64_t entry)
{
    return std::lower_bound(intervals.begin(), intervals.end(), entry,
                            [](const EntryInterval& interval, uint64_t value) { return interval.end <= value; });
}

uint64_t NextSelectedEntry(const std::vector<EntryInterval>& intervals, uint64_t entry, uint64_t end)
{
    if (entry >= end)
    {
        return end;
    }
    const auto interval = FirstOverlappingInterval(intervals, entry);
    return interval == intervals.end() ? end : std::min(end, std::max(entry, interval->begin));
}

uint64_t NextSelectedEntry(const std::vector<EntryInterval>* local, const std::vector<EntryInterval>* global,
                           uint64_t entry, uint64_t end, uint64_t offset)
{
    while (entry < end)
    {
        const auto previous = entry;
        if (local)
        {
            entry = NextSelectedEntry(*local, entry, end);
        }
        if (global && entry < end)
        {
            if (entry > std::numeric_limits<uint64_t>::max() - offset)
            {
                throw IOException("Indexed ROOT event coordinate exceeds UINT64 range");
            }
            const auto interval = FirstOverlappingInterval(*global, entry + offset);
            if (interval == global->end())
            {
                return end;
            }
            if (interval->begin > entry + offset)
            {
                entry = std::min(end, interval->begin - offset);
            }
        }
        if (entry == previous)
        {
            break;
        }
    }
    return entry;
}

void ParseEntrySelectionOptions(const TableFunctionBindInput& input, EntrySelectionMap& sources, bool& active)
{
    auto it = input.named_parameters.find("entry_selection");
    if (it != input.named_parameters.end())
    {
        ParseEntrySelection(sources, active, it->second.ToString());
    }
    it = input.named_parameters.find("entry_selection_file");
    if (it != input.named_parameters.end())
    {
        const auto path = it->second.ToString();
        std::ifstream stream(path);
        if (!stream)
        {
            throw IOException("Failed to open entry_selection_file: " + path);
        }
        const std::string json((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        if (stream.bad())
        {
            throw IOException("Failed to read entry_selection_file: " + path);
        }
        ParseEntrySelection(sources, active, json);
    }
}

} // namespace duckdb::rootlake
