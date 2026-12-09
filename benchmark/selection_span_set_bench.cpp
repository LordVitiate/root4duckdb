#include "root4duckdb/serialized/root_selection_span_set.hpp"

#include <benchmark/benchmark.h>

#include <cstdint>
#include <utility>
#include <vector>

using duckdb::rootlake::SelectionSpanSet;

namespace
{

struct Fixture
{
    explicit Fixture(int64_t count, int64_t stride) : values(static_cast<size_t>(count), 1)
    {
        std::vector<std::vector<int32_t>> coordinates;
        for (int64_t i = 0; i < count; i += stride)
        {
            coordinates.push_back({static_cast<int32_t>(i)});
        }
        selected = coordinates.size();
        selection = SelectionSpanSet::FromCoordinates(std::move(coordinates));
    }

    std::vector<uint64_t> values;
    SelectionSpanSet selection = SelectionSpanSet::None();
    size_t selected = 0;
};

void LinearSelection(benchmark::State& state)
{
    const Fixture fixture(state.range(0), state.range(1));
    for (auto _ : state)
    {
        uint64_t sum = 0;
        for (size_t i = 0; i < fixture.values.size(); ++i)
        {
            const auto coordinate = static_cast<int32_t>(i);
            if (fixture.selection.Accept(&coordinate, 1))
            {
                sum += fixture.values[i];
            }
        }
        if (sum != fixture.selected)
        {
            state.SkipWithError("linear selection returned an incorrect sum");
            break;
        }
        benchmark::DoNotOptimize(sum);
    }
    state.counters["selected"] = static_cast<double>(fixture.selected);
    state.counters["candidates"] = static_cast<double>(fixture.values.size());
    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(fixture.selected));
}

void SpanSelection(benchmark::State& state)
{
    const Fixture fixture(state.range(0), state.range(1));
    for (auto _ : state)
    {
        uint64_t sum = 0;
        for (const auto& span : fixture.selection.Spans())
        {
            for (uint64_t i = span.begin; i < span.end; ++i)
            {
                sum += fixture.values[static_cast<size_t>(i)];
            }
        }
        if (sum != fixture.selected)
        {
            state.SkipWithError("span selection returned an incorrect sum");
            break;
        }
        benchmark::DoNotOptimize(sum);
    }
    state.counters["selected"] = static_cast<double>(fixture.selected);
    state.counters["candidates"] = static_cast<double>(fixture.values.size());
    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(fixture.selected));
}

} // namespace

BENCHMARK(LinearSelection)->Args({238907, 1})->Args({238907, 10})->Args({238907, 96})->Args({238907, 1000});
BENCHMARK(SpanSelection)->Args({238907, 1})->Args({238907, 10})->Args({238907, 96})->Args({238907, 1000});
