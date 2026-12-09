#include "root4duckdb/serialized/root_selection_span_set.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace duckdb::rootlake
{

SelectionSpanSet::SelectionSpanSet(Kind kind) noexcept : kind_(kind) {}

SelectionSpanSet SelectionSpanSet::All() noexcept
{
    return SelectionSpanSet(Kind::ALL);
}

SelectionSpanSet SelectionSpanSet::None() noexcept
{
    return SelectionSpanSet(Kind::NONE);
}

SelectionSpanSet SelectionSpanSet::FromCoordinates(std::vector<std::vector<int32_t>> coordinates)
{
    if (coordinates.empty())
    {
        return None();
    }
    const size_t depth = coordinates.front().size();
    if (!depth)
    {
        throw std::invalid_argument("selected coordinate cannot be empty");
    }
    for (const auto& coordinate : coordinates)
    {
        if (coordinate.size() != depth ||
            std::any_of(coordinate.begin(), coordinate.end(), [](int32_t index) { return index < 0; }))
        {
            throw std::invalid_argument("selected coordinates have invalid depth or negative index");
        }
    }
    std::sort(coordinates.begin(), coordinates.end());
    coordinates.erase(std::unique(coordinates.begin(), coordinates.end()), coordinates.end());
    SelectionSpanSet result(Kind::SPANS);
    result.depth_ = depth;
    for (auto& coordinate : coordinates)
    {
        const uint64_t index = static_cast<uint32_t>(coordinate.back());
        coordinate.pop_back();
        if (!result.spans_.empty() && result.spans_.back().parent == coordinate && result.spans_.back().end == index)
        {
            result.spans_.back().end = index + 1;
        }
        else
        {
            result.spans_.push_back({std::move(coordinate), index, index + 1});
        }
    }
    return result;
}

SelectionSpanSet SelectionSpanSet::RestrictAxis(size_t axis, std::vector<IndexRange> ranges) const
{
    if (Empty())
    {
        return None();
    }
    constexpr uint64_t limit = static_cast<uint64_t>(std::numeric_limits<int32_t>::max()) + 1;
    for (auto& range : ranges)
    {
        range.begin = std::min(range.begin, limit);
        range.end = std::min(range.end, limit);
    }
    ranges.erase(std::remove_if(ranges.begin(), ranges.end(),
                                [](const IndexRange& range) { return range.begin >= range.end; }),
                 ranges.end());
    std::sort(ranges.begin(), ranges.end(),
              [](const IndexRange& a, const IndexRange& b) { return a.begin < b.begin; });
    std::vector<IndexRange> normalized;
    for (const auto& range : ranges)
    {
        if (!normalized.empty() && range.begin <= normalized.back().end)
        {
            normalized.back().end = std::max(normalized.back().end, range.end);
        }
        else
        {
            normalized.push_back(range);
        }
    }
    if (normalized.empty())
    {
        return None();
    }
    if (normalized.size() == 1 && normalized[0].begin == 0 && normalized[0].end == limit)
    {
        return *this;
    }
    SelectionSpanSet result = *this;
    auto axes = axis_restrictions_ ? *axis_restrictions_ : std::vector<AxisRestriction>{};
    for (auto& current : axes)
    {
        if (current.predicate || current.axis != axis)
        {
            continue;
        }
        std::vector<IndexRange> intersection;
        size_t i = 0, j = 0;
        while (i < current.ranges.size() && j < normalized.size())
        {
            const auto begin = std::max(current.ranges[i].begin, normalized[j].begin);
            const auto end = std::min(current.ranges[i].end, normalized[j].end);
            if (begin < end)
            {
                intersection.push_back({begin, end});
            }
            if (current.ranges[i].end < normalized[j].end)
            {
                ++i;
            }
            else
            {
                ++j;
            }
        }
        if (intersection.empty())
        {
            return None();
        }
        current.ranges = std::move(intersection);
        result.axis_restrictions_ = std::make_shared<const std::vector<AxisRestriction>>(std::move(axes));
        return result;
    }
    axes.push_back({axis, std::move(normalized), {}});
    result.axis_restrictions_ = std::make_shared<const std::vector<AxisRestriction>>(std::move(axes));
    return result;
}

SelectionSpanSet SelectionSpanSet::RestrictAxis(size_t axis, std::shared_ptr<const IndexPredicate> predicate) const
{
    if (!predicate)
    {
        throw std::invalid_argument("ROOT index predicate must not be null");
    }
    if (Empty())
    {
        return None();
    }
    SelectionSpanSet result = *this;
    auto axes = axis_restrictions_ ? *axis_restrictions_ : std::vector<AxisRestriction>{};
    axes.push_back({axis, {}, std::move(predicate)});
    result.axis_restrictions_ = std::make_shared<const std::vector<AxisRestriction>>(std::move(axes));
    return result;
}

SelectionSpanSet SelectionSpanSet::RestrictCoordinates(std::shared_ptr<const CoordinatePredicate> predicate) const
{
    if (!predicate || predicate->RequiredDepth() == 0)
    {
        throw std::invalid_argument("ROOT coordinate predicate must reference at least one axis");
    }
    if (Empty())
    {
        return None();
    }
    SelectionSpanSet result = *this;
    auto predicates = coordinate_predicates_ ? *coordinate_predicates_ :
        std::vector<std::shared_ptr<const CoordinatePredicate>>{};
    predicates.push_back(std::move(predicate));
    result.coordinate_predicates_ =
        std::make_shared<const std::vector<std::shared_ptr<const CoordinatePredicate>>>(std::move(predicates));
    return result;
}

uint64_t SelectionSpanSet::NextSelectedIndex(uint64_t start, uint64_t limit) const
{
    if (Empty() || (kind_ == Kind::SPANS && depth_ != 1))
    {
        return limit;
    }
    while (start < limit)
    {
        uint64_t next = start;
        if (kind_ == Kind::SPANS)
        {
            const auto it = std::lower_bound(spans_.begin(), spans_.end(), next,
                                             [](const Span& span, uint64_t value) { return span.end <= value; });
            if (it == spans_.end() || !it->parent.empty())
            {
                return limit;
            }
            next = std::max(next, it->begin);
        }
        if (axis_restrictions_)
        {
            for (const auto& axis : *axis_restrictions_)
            {
                if (axis.axis != 0)
                {
                    continue;
                }
                if (axis.predicate)
                {
                    next = axis.predicate->Next(next, limit);
                    continue;
                }
                const auto it = std::lower_bound(
                    axis.ranges.begin(), axis.ranges.end(), next,
                    [](const IndexRange& range, uint64_t value) { return range.end <= value; });
                if (it == axis.ranges.end())
                {
                    return limit;
                }
                next = std::max(next, it->begin);
            }
        }
        if (next >= limit)
        {
            return limit;
        }
        if (next == start && coordinate_predicates_)
        {
            if (next > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
            {
                return limit;
            }
            const auto coordinate = static_cast<int32_t>(next);
            if (!CoordinatesAccept(&coordinate, 1, false))
            {
                start = next + 1;
                continue;
            }
        }
        if (next == start)
        {
            return next;
        }
        start = next;
    }
    return limit;
}

int SelectionSpanSet::ComparePrefix(const std::vector<int32_t>& parent, const int32_t* prefix, size_t count) noexcept
{
    if (count == 0)
    {
        return 0;
    }
    for (size_t i = 0; i < count; ++i)
    {
        if (parent[i] != prefix[i])
        {
            return parent[i] < prefix[i] ? -1 : 1;
        }
    }
    return 0;
}

bool SelectionSpanSet::AxesAccept(const int32_t* indices, size_t count, bool allow_partial) const
{
    if (axis_restrictions_)
    {
        for (const auto& axis : *axis_restrictions_)
        {
            if (axis.axis >= count)
            {
                if (allow_partial)
                {
                    continue;
                }
                return false;
            }
            if (!indices || indices[axis.axis] < 0)
            {
                return false;
            }
            const uint64_t value = static_cast<uint32_t>(indices[axis.axis]);
            if (axis.predicate)
            {
                if (!axis.predicate->Accept(value))
                {
                    return false;
                }
                continue;
            }
            const auto it =
                std::lower_bound(axis.ranges.begin(), axis.ranges.end(), value,
                                 [](const IndexRange& range, uint64_t index) { return range.end <= index; });
            if (it == axis.ranges.end() || it->begin > value)
            {
                return false;
            }
        }
    }
    return true;
}
bool SelectionSpanSet::CoordinatesAccept(const int32_t* indices, size_t count, bool allow_partial) const
{
    if (!coordinate_predicates_)
    {
        return true;
    }
    for (const auto& predicate : *coordinate_predicates_)
    {
        if (count < predicate->RequiredDepth())
        {
            if (allow_partial)
            {
                continue;
            }
            return false;
        }
        if (!indices || !predicate->Accept(indices, count))
        {
            return false;
        }
    }
    return true;
}

bool SelectionSpanSet::SpansAccept(const int32_t* indices, size_t count) const noexcept
{
    if (kind_ == Kind::NONE)
    {
        return false;
    }
    if (kind_ == Kind::SPANS)
    {
        if (!indices || count < depth_ || indices[depth_ - 1] < 0)
        {
            return false;
        }
        const uint64_t index = static_cast<uint32_t>(indices[depth_ - 1]);
        size_t low = 0;
        size_t high = spans_.size();
        while (low < high)
        {
            const size_t middle = low + (high - low) / 2;
            const auto& span = spans_[middle];
            const int comparison = ComparePrefix(span.parent, indices, depth_ - 1);
            if (comparison < 0 || (comparison == 0 && span.end <= index))
            {
                low = middle + 1;
            }
            else
            {
                high = middle;
            }
        }
        if (low == spans_.size() || ComparePrefix(spans_[low].parent, indices, depth_ - 1) != 0 ||
            spans_[low].begin > index)
        {
            return false;
        }
    }
    return true;
}

bool SelectionSpanSet::Accept(const int32_t* indices, size_t count) const
{
    return SpansAccept(indices, count) && AxesAccept(indices, count, false) &&
           CoordinatesAccept(indices, count, false);
}

bool SelectionSpanSet::Accept(const std::vector<int32_t>& indices) const
{
    return Accept(indices.data(), indices.size());
}

bool SelectionSpanSet::MayContain(const int32_t* indices, size_t count) const
{
    if (kind_ == Kind::NONE || !AxesAccept(indices, count, true) || !CoordinatesAccept(indices, count, true))
    {
        return false;
    }
    if (kind_ == Kind::ALL)
    {
        return true;
    }
    if (count >= depth_)
    {
        return SpansAccept(indices, count);
    }
    if (!indices && count)
    {
        return false;
    }
    size_t low = 0;
    size_t high = spans_.size();
    while (low < high)
    {
        const size_t middle = low + (high - low) / 2;
        if (ComparePrefix(spans_[middle].parent, indices, count) < 0)
        {
            low = middle + 1;
        }
        else
        {
            high = middle;
        }
    }
    return low < spans_.size() && ComparePrefix(spans_[low].parent, indices, count) == 0;
}

bool SelectionSpanSet::MayContain(const std::vector<int32_t>& indices) const
{
    return MayContain(indices.data(), indices.size());
}

bool SelectionSpanSet::SpanLess(const Span& lhs, const Span& rhs) noexcept
{
    return lhs.parent < rhs.parent || (lhs.parent == rhs.parent && lhs.begin < rhs.begin);
}

bool SelectionSpanSet::SpanEndsBefore(const Span& lhs, const Span& rhs) noexcept
{
    return lhs.parent < rhs.parent || (lhs.parent == rhs.parent && lhs.end < rhs.end);
}

bool SelectionSpanSet::AxisAllowsAny(size_t axis, uint64_t begin, uint64_t end) const
{
    if (begin >= end || !axis_restrictions_)
    {
        return begin < end;
    }
    uint64_t candidate = begin;
    while (candidate < end)
    {
        uint64_t next = candidate;
        bool restricted = false;
        for (const auto& restriction : *axis_restrictions_)
        {
            if (restriction.axis != axis)
            {
                continue;
            }
            restricted = true;
            uint64_t selected = end;
            if (restriction.predicate)
            {
                selected = restriction.predicate->Next(candidate, end);
            }
            else
            {
                const auto it = std::lower_bound(
                    restriction.ranges.begin(), restriction.ranges.end(), candidate,
                    [](const IndexRange& range, uint64_t value) { return range.end <= value; });
                if (it != restriction.ranges.end())
                {
                    selected = std::max(candidate, it->begin);
                }
            }
            if (selected >= end)
            {
                return false;
            }
            next = std::max(next, selected);
        }
        if (!restricted || next == candidate)
        {
            return true;
        }
        candidate = next;
    }
    return false;
}

void SelectionSpanSet::RequireSameDepth(const SelectionSpanSet& other) const
{
    if (depth_ != other.depth_)
    {
        throw std::invalid_argument("cannot combine selections of different nesting depths");
    }
}

SelectionSpanSet SelectionSpanSet::Union(const SelectionSpanSet& other) const
{
    if (IsAll() || other.IsAll())
    {
        return All();
    }
    if (Empty())
    {
        return other;
    }
    if (other.Empty())
    {
        return *this;
    }
    if (axis_restrictions_ || other.axis_restrictions_ || coordinate_predicates_ || other.coordinate_predicates_)
    {
        throw std::invalid_argument("union of independent predicates requires a disjunctive selection");
    }
    if (kind_ == Kind::ALL || other.kind_ == Kind::ALL)
    {
        return All();
    }
    if (Empty())
    {
        return other;
    }
    if (other.Empty())
    {
        return *this;
    }
    RequireSameDepth(other);
    SelectionSpanSet result(Kind::SPANS);
    result.depth_ = depth_;
    result.spans_ = spans_;
    result.spans_.insert(result.spans_.end(), other.spans_.begin(), other.spans_.end());
    std::sort(result.spans_.begin(), result.spans_.end(), SpanLess);
    std::vector<Span> merged;
    merged.reserve(result.spans_.size());
    for (auto& span : result.spans_)
    {
        if (!merged.empty() && merged.back().parent == span.parent && merged.back().end >= span.begin)
        {
            merged.back().end = std::max(merged.back().end, span.end);
        }
        else
        {
            merged.push_back(std::move(span));
        }
    }
    result.spans_ = std::move(merged);
    return result;
}

SelectionSpanSet SelectionSpanSet::Intersect(const SelectionSpanSet& other) const
{
    if (axis_restrictions_ || other.axis_restrictions_ || coordinate_predicates_ || other.coordinate_predicates_)
    {
        SelectionSpanSet left = *this, right = other;
        left.axis_restrictions_.reset();
        right.axis_restrictions_.reset();
        left.coordinate_predicates_.reset();
        right.coordinate_predicates_.reset();
        auto result = left.Intersect(right);
        if (axis_restrictions_)
        {
            for (const auto& axis : *axis_restrictions_)
            {
                result = axis.predicate ? result.RestrictAxis(axis.axis, axis.predicate)
                                        : result.RestrictAxis(axis.axis, axis.ranges);
            }
        }
        if (other.axis_restrictions_)
        {
            for (const auto& axis : *other.axis_restrictions_)
            {
                result = axis.predicate ? result.RestrictAxis(axis.axis, axis.predicate)
                                        : result.RestrictAxis(axis.axis, axis.ranges);
            }
        }
        if (coordinate_predicates_)
        {
            for (const auto& predicate : *coordinate_predicates_)
            {
                result = result.RestrictCoordinates(predicate);
            }
        }
        if (other.coordinate_predicates_)
        {
            for (const auto& predicate : *other.coordinate_predicates_)
            {
                result = result.RestrictCoordinates(predicate);
            }
        }
    return result;
    }
    if (Empty() || other.Empty())
    {
        return None();
    }
    if (kind_ == Kind::ALL)
    {
        return other;
    }
    if (other.kind_ == Kind::ALL)
    {
        return *this;
    }
    if (depth_ != other.depth_)
    {
        const auto& deeper = depth_ > other.depth_ ? *this : other;
        const auto& shallower = depth_ < other.depth_ ? *this : other;
        SelectionSpanSet result(Kind::SPANS);
        result.depth_ = deeper.depth_;
        for (const auto& span : deeper.spans_)
        {
            if (shallower.Accept(span.parent))
            {
                result.spans_.push_back(span);
            }
        }
        return result.spans_.empty() ? None() : result;
    }
    SelectionSpanSet result(Kind::SPANS);
    result.depth_ = depth_;
    size_t left_index = 0;
    size_t right_index = 0;
    while (left_index < spans_.size() && right_index < other.spans_.size())
    {
        const auto& left = spans_[left_index];
        const auto& right = other.spans_[right_index];
        const auto begin = std::max(left.begin, right.begin);
        const auto end = std::min(left.end, right.end);
        if (left.parent == right.parent && begin < end)
        {
            result.spans_.push_back({left.parent, begin, end});
        }
        if (SpanEndsBefore(left, right))
        {
            ++left_index;
        }
        else
        {
            ++right_index;
        }
    }
    return result.spans_.empty() ? None() : result;
}

SelectionSpanSet SelectionSpanSet::ProjectParents() const
{
    size_t depth = depth_;
    if (axis_restrictions_)
    {
        for (const auto& axis : *axis_restrictions_)
        {
            depth = std::max(depth, axis.axis + 1);
        }
    }
    if (coordinate_predicates_)
    {
        for (const auto& predicate : *coordinate_predicates_)
        {
            depth = std::max(depth, predicate->RequiredDepth());
        }
    }
    return ProjectToDepth(depth ? depth - 1 : 0);
}

SelectionSpanSet SelectionSpanSet::ProjectToDepth(size_t target_depth) const
{
    if (Empty())
    {
        return None();
    }
    SelectionSpanSet result = *this;
    while (result.kind_ == Kind::SPANS && result.depth_ > target_depth)
    {
        const size_t projected_axis = result.depth_ - 1;
        if (result.depth_ == 1 && target_depth == 0)
        {
            for (const auto& span : result.spans_)
            {
                if (result.AxisAllowsAny(projected_axis, span.begin, span.end))
                {
                    return All();
                }
            }
            return None();
        }
        std::vector<std::vector<int32_t>> parents;
        parents.reserve(result.spans_.size());
        for (const auto& span : result.spans_)
        {
            if (result.AxisAllowsAny(projected_axis, span.begin, span.end))
            {
                parents.push_back(span.parent);
            }
        }
        if (parents.empty())
        {
            return None();
        }
        const auto previous_axes = result.axis_restrictions_;
        const auto previous_predicates = result.coordinate_predicates_;
        result = FromCoordinates(std::move(parents));
        result.coordinate_predicates_ = previous_predicates;
        if (previous_axes)
        {
            auto axes = std::make_shared<std::vector<AxisRestriction>>();
            for (const auto& restriction : *previous_axes)
            {
                if (restriction.axis < result.depth_)
                {
                    axes->push_back(restriction);
                }
            }
            if (!axes->empty())
            {
                result.axis_restrictions_ = std::move(axes);
            }
        }
    }
    if (result.axis_restrictions_ && target_depth)
    {
        auto axes = std::make_shared<std::vector<AxisRestriction>>();
        for (const auto& restriction : *result.axis_restrictions_)
        {
            if (restriction.axis < target_depth)
            {
                axes->push_back(restriction);
            }
        }
        if (axes->empty())
        {
            result.axis_restrictions_.reset();
        }
        else
        {
            result.axis_restrictions_ = std::move(axes);
        }
    }
    else if (!target_depth)
    {
        result.axis_restrictions_.reset();
    }
    if (result.coordinate_predicates_)
    {
        auto predicates = std::make_shared<std::vector<std::shared_ptr<const CoordinatePredicate>>>();
        for (const auto& predicate : *result.coordinate_predicates_)
        {
            if (predicate->RequiredDepth() <= target_depth)
            {
                predicates->push_back(predicate);
            }
        }
        if (predicates->empty())
        {
            result.coordinate_predicates_.reset();
        }
        else
        {
            result.coordinate_predicates_ = std::move(predicates);
        }
    }
    return result;
}

bool SelectionSpanSet::Empty() const noexcept
{
    return kind_ == Kind::NONE || (kind_ == Kind::SPANS && spans_.empty());
}
bool SelectionSpanSet::IsAll() const noexcept
{
    return kind_ == Kind::ALL && !axis_restrictions_ && !coordinate_predicates_;
}
size_t SelectionSpanSet::Depth() const noexcept { return depth_; }
size_t SelectionSpanSet::CountSpans() const noexcept { return spans_.size(); }
const std::vector<SelectionSpanSet::Span>& SelectionSpanSet::Spans() const noexcept { return spans_; }

} // namespace duckdb::rootlake
