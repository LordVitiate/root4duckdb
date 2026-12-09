#include "root4duckdb/reader/root_block_decoder.hpp"

#include <benchmark/benchmark.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>

using duckdb::rootlake::DecodeRootBlock;

namespace
{

std::vector<uint8_t> MakeZlibBlock(const std::vector<uint8_t>& raw)
{
    if (raw.size() >= (1U << 24U))
    {
        throw std::invalid_argument("ROOT section size exceeds 24-bit header");
    }
    uLongf bound = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> compressed(9 + static_cast<size_t>(bound));
    if (compress2(compressed.data() + 9, &bound, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK)
    {
        throw std::runtime_error("zlib compression failed");
    }
    compressed.resize(9 + static_cast<size_t>(bound));
    compressed[0] = 'Z';
    compressed[1] = 'L';
    compressed[2] = 8;
    for (size_t i = 0; i < 3; ++i)
    {
        compressed[3 + i] = static_cast<uint8_t>(bound >> (8 * i));
        compressed[6 + i] = static_cast<uint8_t>(raw.size() >> (8 * i));
    }
    return compressed;
}

void RootZlibDecode(benchmark::State& state)
{
    const size_t size = static_cast<size_t>(state.range(0));
    std::vector<uint8_t> raw(size);
    for (size_t i = 0; i < size; ++i)
    {
        raw[i] = static_cast<uint8_t>((i * 37 + i / 4096) % 251);
    }
    const auto compressed = MakeZlibBlock(raw);
    std::vector<uint8_t> output(size);
    std::string failure;
    if (!DecodeRootBlock(compressed.data(), compressed.size(), output.data(), output.size(), true, nullptr, failure) ||
        output != raw)
    {
        state.SkipWithError(failure.empty() ? "decoded bytes differ from original" : failure.c_str());
        return;
    }
    for (auto _ : state)
    {
        if (!DecodeRootBlock(compressed.data(), compressed.size(), output.data(), output.size(), true, nullptr, failure))
        {
            state.SkipWithError(failure.c_str());
            break;
        }
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    state.counters["ratio"] = static_cast<double>(size) / static_cast<double>(compressed.size());
    state.SetBytesProcessed(state.iterations() * static_cast<int64_t>(size));
}

} // namespace

BENCHMARK(RootZlibDecode)->Arg(32 * 1024)->Arg(256 * 1024)->Arg(1024 * 1024)->Arg(8 * 1024 * 1024);
