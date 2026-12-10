#include "root4duckdb/graph/graph_root_selection.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"

#include <algorithm>
#include <limits>
#include <unordered_map>

namespace duckdb::rootlake::graph
{
namespace
{
using Coordinates = std::vector<std::vector<int32_t>>;
using EntryCoordinates = std::unordered_map<uint64_t, Coordinates>;

class SelectedCoordinates final : public SelectionSpanSet::CoordinatePredicate
{
  public:
    SelectedCoordinates(std::vector<size_t> axes_p, Coordinates coordinates_p)
        : axes(std::move(axes_p)), coordinates(std::move(coordinates_p))
    {
        std::sort(coordinates.begin(), coordinates.end());
        coordinates.erase(std::unique(coordinates.begin(), coordinates.end()), coordinates.end());
    }

    size_t RequiredDepth() const noexcept override { return axes.back() + 1; }

    bool Accept(const int32_t* indices, size_t count) const override
    {
        if (!indices || count < RequiredDepth())
        {
            return false;
        }
        const auto found = std::lower_bound(coordinates.begin(), coordinates.end(), indices,
            [&](const auto& tuple, const int32_t* actual)
            {
                for (size_t i = 0; i < axes.size(); ++i)
                {
                    if (tuple[i] != actual[axes[i]])
                    {
                        return tuple[i] < actual[axes[i]];
                    }
                }
                return false;
            });
        if (found == coordinates.end())
        {
            return false;
        }
        for (size_t i = 0; i < axes.size(); ++i)
        {
            if ((*found)[i] != indices[axes[i]])
            {
                return false;
            }
        }
        return true;
    }

  private:
    std::vector<size_t> axes;
    Coordinates coordinates;
};

SelectionSpanSet CoordinateSelection(const std::vector<size_t>& axes, Coordinates coordinates)
{
    if (axes.back() + 1 == axes.size())
    {
        return SelectionSpanSet::FromCoordinates(std::move(coordinates));
    }
    return SelectionSpanSet::All().RestrictCoordinates(
        std::make_shared<SelectedCoordinates>(axes, std::move(coordinates)));
}

idx_t FindKey(const vector<GraphSelectionKey>& keys, column_t column, const LogicalType& type)
{
    for (idx_t i = 0; i < keys.size(); ++i)
    {
        if (keys[i].source_column == column && keys[i].storage_type == type)
        {
            return i;
        }
    }
    return keys.size();
}

void IntersectManualSelection(const DatasetBindData& bind, EntrySelectionMap& selection)
{
    if (!bind.entry_selection_active)
    {
        return;
    }
    for (auto it = selection.begin(); it != selection.end();)
    {
        const auto old = bind.entry_selection.find(it->first);
        if (old == bind.entry_selection.end())
        {
            it = selection.erase(it);
            continue;
        }
        it->second = IntersectIntervals(it->second, old->second);
        if (it->second.empty())
        {
            it = selection.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

std::shared_ptr<const RootEntryCoordinateSelection> BuildCoordinates(
    const DatasetBindData& bind, const vector<GraphSelectionKey>& keys, const GraphKeyRows& rows,
    idx_t source, idx_t entry, idx_t event)
{
    vector<idx_t> positions;
    std::vector<size_t> axes;
    for (idx_t axis = 1; axis <= bind.index_names.size(); ++axis)
    {
        const auto key = FindKey(keys, axis, LogicalType::INTEGER);
        if (key != keys.size())
        {
            positions.push_back(key);
            axes.push_back(axis - 1);
        }
    }
    if (axes.empty())
    {
        return nullptr;
    }
    auto result = std::make_shared<RootEntryCoordinateSelection>();
    result->by_source = source != keys.size();
    result->by_entry = entry != keys.size();
    result->by_event = event != keys.size() && !(result->by_source && result->by_entry);
    std::unordered_map<std::string, EntryCoordinates> files;
    EntryCoordinates events;
    for (const auto& row : rows)
    {
        std::vector<int32_t> coordinate;
        coordinate.reserve(positions.size());
        for (const auto position : positions)
        {
            coordinate.push_back(row[position].GetValue<int32_t>());
        }
        if (std::any_of(coordinate.begin(), coordinate.end(), [](int32_t index) { return index < 0; }))
        {
            continue;
        }
        if (result->by_event)
        {
            events[row[event].GetValue<uint64_t>()].push_back(std::move(coordinate));
        }
        else
        {
            const auto file_id = result->by_source ? StringValue::Get(row[source]) : std::string();
            const auto entry_id = result->by_entry ? row[entry].GetValue<uint64_t>() : 0;
            files[file_id][entry_id].push_back(std::move(coordinate));
        }
    }
    for (auto& item : events)
    {
        result->events.emplace(item.first, CoordinateSelection(axes, std::move(item.second)));
    }
    for (auto& file : files)
    {
        auto& target = result->files[file.first];
        for (auto& item : file.second)
        {
            target.emplace(item.first, CoordinateSelection(axes, std::move(item.second)));
        }
    }
    return result;
}
}

bool SupportsRootSelection(const FunctionData& data)
{
    const auto& bind = data.Cast<DatasetBindData>();
    return bind.row_limit == std::numeric_limits<uint64_t>::max();
}

unique_ptr<FunctionData> RootEntrySelection(const FunctionData& data, const vector<GraphSelectionKey>& keys,
                                            const GraphKeyRows& rows)
{
    const auto& bind = data.Cast<DatasetBindData>();
    const auto source = FindKey(keys, bind.source_id_column, LogicalType::VARCHAR);
    const auto entry = FindKey(keys, bind.entry_id_column, LogicalType::UBIGINT);
    const auto event = FindKey(keys, 0, LogicalType::UBIGINT);
    const bool local = source != keys.size() && entry != keys.size();
    auto coordinates = BuildCoordinates(bind, keys, rows, source, entry, event);
    if (!local && event == keys.size() && !coordinates)
    {
        return nullptr;
    }
    EntrySelectionMap selection;
    std::vector<EntryInterval> events;
    for (const auto& row : rows)
    {
        if (local)
        {
            const auto id = row[entry].GetValue<uint64_t>();
            if (id == std::numeric_limits<uint64_t>::max())
            {
                return nullptr;
            }
            selection[StringValue::Get(row[source])].push_back({id, id + 1});
        }
        if (event != keys.size())
        {
            const auto id = row[event].GetValue<uint64_t>();
            if (id == std::numeric_limits<uint64_t>::max())
            {
                return nullptr;
            }
            events.push_back({id, id + 1});
        }
    }
    auto copy = bind.Copy();
    auto& runtime = copy->Cast<DatasetBindData>();
    if (local)
    {
        for (auto& item : selection)
        {
            NormalizeIntervals(item.second);
        }
        IntersectManualSelection(bind, selection);
        runtime.entry_selection = std::move(selection);
        runtime.entry_selection_active = true;
    }
    if (event != keys.size())
    {
        NormalizeIntervals(events);
        RootUnsignedFilterRange range;
        range.known = true;
        range.impossible = events.empty();
        if (!events.empty())
        {
            range.lower = events.front().begin;
            range.upper = events.back().end - 1;
        }
        range.entries = std::move(events);
        runtime.event_pruning = IntersectRootUnsignedRanges(bind.event_pruning, range);
    }
    runtime.graph_coordinates = std::move(coordinates);
    return copy;
}
}
