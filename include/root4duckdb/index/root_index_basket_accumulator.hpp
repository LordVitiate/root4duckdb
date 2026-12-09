#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_BASKET_ACCUMULATOR_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_BASKET_ACCUMULATOR_HPP

#include "root4duckdb/index/root_bloom_builder.hpp"
#include "root4duckdb/reader/root_numeric_buffer.hpp"

#include <cstdint>
#include <limits>
#include <string>

namespace duckdb::rootlake
{

struct RootIndexBasketAccumulator
{
    RootIndexBasketAccumulator(uint32_t bloom_bytes, double bloom_fpr, uint32_t id);
    void Add(const RootNumericBuffer& values, bool statistics_enabled);

    uint32_t basket_id = 0;
    uint64_t entry_begin = 0;
    uint64_t entry_end = 0;
    uint64_t physical_offset = 0;
    uint32_t key_length = 0;
    uint32_t compressed_size = 0;
    uint32_t uncompressed_size = 0;
    uint64_t value_count = 0;
    uint64_t null_count = 0;
    uint64_t nan_count = 0;
    uint64_t pos_inf_count = 0;
    uint64_t neg_inf_count = 0;
    uint64_t finite_count = 0;
    std::string section_map;
    double min_value = std::numeric_limits<double>::infinity();
    double max_value = -std::numeric_limits<double>::infinity();
    bool bloom_enabled = false;
    RootBloomBuilder bloom;
};

} // namespace duckdb::rootlake

#endif
