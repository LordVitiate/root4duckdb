#ifndef ROOT4DUCKDB_CORE_ROOT_FILE_UNAVAILABLE_EXCEPTION_HPP
#define ROOT4DUCKDB_CORE_ROOT_FILE_UNAVAILABLE_EXCEPTION_HPP

#include <cstdint>
#include <stdexcept>
#include <string>

namespace duckdb::rootlake
{

/// Signals that a remote or local ROOT file exhausted its open budget.
class RootFileUnavailableException : public std::runtime_error
{
  public:
    RootFileUnavailableException(std::string message, uint32_t attempts, uint64_t elapsed_us);

    uint32_t Attempts() const noexcept;
    uint64_t ElapsedUs() const noexcept;

  private:
    uint32_t attempts_;
    uint64_t elapsed_us_;
};

} // namespace duckdb::rootlake

#endif
