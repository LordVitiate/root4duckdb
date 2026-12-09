#ifndef ROOT4DUCKDB_CORE_ROOT_FILE_OPEN_RESULT_HPP
#define ROOT4DUCKDB_CORE_ROOT_FILE_OPEN_RESULT_HPP

#include "root4duckdb/core/root_headers.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace duckdb::rootlake
{

/// Result and retry telemetry for a ROOT file open.
struct RootFileOpenResult
{
    std::unique_ptr<TFile> file;
    uint32_t attempts = 0;
    uint64_t elapsed_us = 0;
    std::string error;

    explicit operator bool() const;
};

} // namespace duckdb::rootlake

#endif
