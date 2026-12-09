#ifndef ROOT4DUCKDB_INDEX_ROOT_BLOOM_FILTER_HPP
#define ROOT4DUCKDB_INDEX_ROOT_BLOOM_FILTER_HPP

#include "root4duckdb/index/root_bloom_types.hpp"

namespace duckdb::rootlake
{

/// Reads optional Bloom metadata without risking false rejection.
class RootBloomFilter
{
  public:
    /// Returns true for matches and for unsupported payloads.
    static bool MayContain(const std::string& bytes, double value);
};

} // namespace duckdb::rootlake

#endif
