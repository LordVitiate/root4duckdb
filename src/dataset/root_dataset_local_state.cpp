#include "root4duckdb/dataset/root_dataset_local_state.hpp"

#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/core/root_io_diagnostic.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"

namespace duckdb::rootlake
{

DatasetLocalState::DatasetLocalState() = default;
DatasetLocalState::~DatasetLocalState() = default;

} // namespace duckdb::rootlake
