#include "root4duckdb/reader/root_access_options.hpp"
#include "duckdb/common/exception.hpp"

namespace duckdb::rootlake
{

void RootAccessOptions::Validate() const
{
    if (max_entry_bytes < 12)
    {
        throw InvalidInputException("raw_max_entry_bytes must be at least 12");
    }
    if (max_values_per_entry == 0)
    {
        throw InvalidInputException("raw_max_values_per_entry must be positive");
    }
}

} // namespace duckdb::rootlake
