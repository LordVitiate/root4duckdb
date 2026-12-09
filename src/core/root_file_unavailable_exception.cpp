#include "root4duckdb/core/root_file_unavailable_exception.hpp"

#include <utility>

namespace duckdb::rootlake
{

RootFileUnavailableException::RootFileUnavailableException(std::string message, uint32_t attempts, uint64_t elapsed_us)
    : std::runtime_error(std::move(message)), attempts_(attempts), elapsed_us_(elapsed_us)
{
}

uint32_t RootFileUnavailableException::Attempts() const noexcept
{
    return attempts_;
}

uint64_t RootFileUnavailableException::ElapsedUs() const noexcept
{
    return elapsed_us_;
}

} // namespace duckdb::rootlake
