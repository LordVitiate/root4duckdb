#include "root4duckdb/serialized/root_selection_span_set.hpp"

#include <cassert>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

using duckdb::rootlake::SelectionSpanSet;

class OddIndexPredicate final : public SelectionSpanSet::IndexPredicate
{
  public:
    bool Accept(uint64_t index) const override { return index % 2 == 1; }
    uint64_t Next(uint64_t start, uint64_t limit) const override
    {
        const auto selected = start + (start % 2 == 0);
        return selected < limit ? selected : limit;
    }
};

class TrackOrParameter final : public SelectionSpanSet::CoordinatePredicate
{
  public:
    size_t RequiredDepth() const noexcept override { return 2; }
    bool Accept(const int32_t* indices, size_t count) const override
    {
        return count >= 2 && (indices[0] == 1 || indices[1] == 2);
    }
};

class ThreeAxisPredicate final : public SelectionSpanSet::CoordinatePredicate
{
  public:
    size_t RequiredDepth() const noexcept override { return 3; }
    bool Accept(const int32_t* indices, size_t count) const override
    {
        return count >= 3 && (indices[0] == 1 || indices[1] == 2 || indices[2] == 3);
    }
};

int main()
{
    const auto none = SelectionSpanSet::None();
    const auto all = SelectionSpanSet::All();
    const int32_t coordinates[] = {17, 2, 5};
    assert(!none.Accept(coordinates, 3));
    assert(all.Accept(coordinates, 3));

    const auto tracks = SelectionSpanSet::FromCoordinates({{3}, {17}, {42}, {17}});
    assert(tracks.Depth() == 1);
    assert(tracks.CountSpans() == 3);
    assert(tracks.Accept(coordinates, 3));
    assert(!tracks.Accept(std::vector<int32_t>{7, 2, 5}));

    const auto nested = SelectionSpanSet::FromCoordinates({{3, 0}, {3, 2}, {17, 1}, {17, 2}, {17, 3}});
    assert(nested.Depth() == 2);
    assert(nested.CountSpans() == 3);
    assert(nested.Accept(std::vector<int32_t>{17, 2, 5}));
    assert(!nested.Accept(std::vector<int32_t>{17, 0, 5}));
    assert(nested.MayContain(std::vector<int32_t>{17}));
    assert(nested.MayContain(nullptr, 0));
    assert(!nested.MayContain(std::vector<int32_t>{42}));
    assert(nested.ProjectParents().Accept(std::vector<int32_t>{3, 9}));
    assert(nested.ProjectParents().Accept(std::vector<int32_t>{17, 0}));

    const auto first = SelectionSpanSet::FromCoordinates({{3}, {4}, {5}, {17}});
    const auto second = SelectionSpanSet::FromCoordinates({{5}, {17}, {42}});
    assert(first.Intersect(second).CountSpans() == 2);
    assert(first.Union(second).CountSpans() == 3);
    assert(first.Intersect(all).CountSpans() == first.CountSpans());
    assert(first.Intersect(none).Empty());
    const auto deep = SelectionSpanSet::FromCoordinates({{3, 2, 1}, {17, 2, 0}, {42, 0, 5}});
    const auto common = tracks.Intersect(deep);
    assert(common.Depth() == 3);
    assert(common.CountSpans() == 3);
    assert(common.Accept(std::vector<int32_t>{17, 2, 0, 8}));
    assert(!common.Accept(std::vector<int32_t>{4, 2, 0}));
    const auto restricted = nested.Intersect(deep);
    assert(restricted.CountSpans() == 2);
    assert(restricted.Accept(std::vector<int32_t>{3, 2, 1}));
    assert(restricted.Accept(std::vector<int32_t>{17, 2, 0}));
    assert(restricted.ProjectToDepth(1).Accept(std::vector<int32_t>{17, 42}));
    assert(restricted.ProjectToDepth(0).IsAll());
    const auto single = all.RestrictAxis(0, {{9, 10}});
    assert(!single.IsAll());
    assert(single.Accept(std::vector<int32_t>{9}));
    assert(!single.Accept(std::vector<int32_t>{8}));
    assert(single.NextSelectedIndex(0, 11) == 9);
    assert(single.NextSelectedIndex(10, 11) == 11);
    const auto disjoint = all.RestrictAxis(0, {{2, 3}, {9, 10}});
    assert(disjoint.NextSelectedIndex(0, 11) == 2);
    assert(disjoint.NextSelectedIndex(3, 11) == 9);
    const auto axes = nested.RestrictAxis(1, {{2, 3}});
    assert(axes.Accept(std::vector<int32_t>{17, 2}));
    assert(!axes.Accept(std::vector<int32_t>{17, 1}));
    assert(axes.MayContain(std::vector<int32_t>{17}));
    assert(!axes.MayContain(std::vector<int32_t>{3, 1}));
    const auto combined = axes.Intersect(all.RestrictAxis(0, {{17, 18}}));
    assert(combined.Accept(std::vector<int32_t>{17, 2}));
    assert(!combined.Accept(std::vector<int32_t>{3, 2}));
    assert(all.RestrictAxis(0, {{9, 10}}).RestrictAxis(0, {{0, 9}}).Empty());
    const auto odd = all.RestrictAxis(0, std::make_shared<OddIndexPredicate>());
    assert(!odd.Accept(std::vector<int32_t>{}));
    assert(!odd.Accept(std::vector<int32_t>{2}));
    assert(odd.Accept(std::vector<int32_t>{3}));
    assert(odd.MayContain(std::vector<int32_t>{}));
    assert(odd.NextSelectedIndex(0, 11) == 1);
    assert(odd.NextSelectedIndex(2, 11) == 3);
    assert(odd.NextSelectedIndex(10, 11) == 11);
    assert(odd.Union(none).Accept(std::vector<int32_t>{3}));
    assert(odd.Union(all).IsAll());
    const auto only_nine = odd.Intersect(single);
    assert(only_nine.NextSelectedIndex(0, 11) == 9);
    assert(!only_nine.Accept(std::vector<int32_t>{7}));
    const auto axis_one = all.RestrictAxis(1, std::make_shared<OddIndexPredicate>());
    assert(!axis_one.Accept(std::vector<int32_t>{9}));
    assert(axis_one.MayContain(std::vector<int32_t>{9}));
    assert(axis_one.Accept(std::vector<int32_t>{9, 3}));
    assert(!axis_one.Accept(std::vector<int32_t>{9, 2}));
    assert(axis_one.ProjectToDepth(1).IsAll());
    const auto axes_projected = axes.ProjectToDepth(1);
    assert(axes_projected.Accept(std::vector<int32_t>{17}));
    assert(axes_projected.Accept(std::vector<int32_t>{3}));

    const auto projected_range =
        SelectionSpanSet::FromCoordinates({{3, 0}, {17, 2}}).RestrictAxis(1, {{2, 3}}).ProjectToDepth(1);
    assert(!projected_range.Accept(std::vector<int32_t>{3}));
    assert(projected_range.Accept(std::vector<int32_t>{17}));

    const auto projected_predicate = SelectionSpanSet::FromCoordinates({{3, 2}, {17, 3}})
                                         .RestrictAxis(1, std::make_shared<OddIndexPredicate>())
                                         .ProjectToDepth(1);
    assert(!projected_predicate.Accept(std::vector<int32_t>{3}));
    assert(projected_predicate.Accept(std::vector<int32_t>{17}));
    const auto scalar_none =
        SelectionSpanSet::FromCoordinates({{3}}).RestrictAxis(0, {{4, 5}}).ProjectToDepth(0);
    assert(scalar_none.Empty());
    const auto multidimensional = all.RestrictCoordinates(std::make_shared<TrackOrParameter>());
    assert(multidimensional.MayContain(std::vector<int32_t>{0}));
    assert(multidimensional.MayContain(std::vector<int32_t>{1}));
    assert(!multidimensional.Accept(std::vector<int32_t>{0}));
    assert(multidimensional.Accept(std::vector<int32_t>{0, 2}));
    assert(multidimensional.Accept(std::vector<int32_t>{1, 0}));
    assert(!multidimensional.Accept(std::vector<int32_t>{0, 0}));
    assert(!multidimensional.Accept(std::vector<int32_t>{2, 3}));
    const auto alongside_paths = nested.Intersect(multidimensional);
    assert(alongside_paths.MayContain(std::vector<int32_t>{3}));
    assert(alongside_paths.Accept(std::vector<int32_t>{3, 2}));
    assert(!alongside_paths.Accept(std::vector<int32_t>{3, 0}));
    assert(!alongside_paths.Accept(std::vector<int32_t>{17, 1}));
    assert(alongside_paths.Accept(std::vector<int32_t>{17, 2}));
    assert(alongside_paths.ProjectToDepth(1).Accept(std::vector<int32_t>{3}));
    assert(multidimensional.ProjectToDepth(1).IsAll());
    const auto three_axes = all.RestrictCoordinates(std::make_shared<ThreeAxisPredicate>());
    assert(three_axes.MayContain(std::vector<int32_t>{0, 0}));
    assert(three_axes.Accept(std::vector<int32_t>{0, 0, 3}));
    assert(!three_axes.Accept(std::vector<int32_t>{0, 0, 1}));
    assert(three_axes.ProjectToDepth(2).IsAll());
    const auto nested_and_three = tracks.Intersect(three_axes);
    assert(nested_and_three.MayContain(std::vector<int32_t>{3}));
    assert(nested_and_three.MayContain(std::vector<int32_t>{3, 0}));
    assert(nested_and_three.Accept(std::vector<int32_t>{3, 0, 3}));
    assert(!nested_and_three.Accept(std::vector<int32_t>{3, 0, 1}));
    const auto last = SelectionSpanSet::FromCoordinates({{std::numeric_limits<int32_t>::max()}});
    assert(last.Accept(std::vector<int32_t>{std::numeric_limits<int32_t>::max()}));
    assert(last.Spans().front().end == static_cast<uint64_t>(std::numeric_limits<int32_t>::max()) + 1);
    bool rejected = false;
    try
    {
        (void)SelectionSpanSet::FromCoordinates({{1, 2}, {3}});
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    assert(rejected);
    return 0;
}
