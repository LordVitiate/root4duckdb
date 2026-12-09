#include "root4duckdb/histogram/root_histogram_types.hpp"

namespace duckdb::rootlake
{

const char* RootHistogramViewName(RootHistogramView view)
{
    switch (view)
    {
    case RootHistogramView::BINS:
        return "bins";
    case RootHistogramView::AXES:
        return "axes";
    case RootHistogramView::META:
        return "meta";
    }
    return "unknown";
}

} // namespace duckdb::rootlake
