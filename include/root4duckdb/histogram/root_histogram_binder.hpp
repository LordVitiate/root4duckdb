#ifndef ROOT4DUCKDB_HISTOGRAM_ROOT_HISTOGRAM_BINDER_HPP
#define ROOT4DUCKDB_HISTOGRAM_ROOT_HISTOGRAM_BINDER_HPP

#include "root4duckdb/histogram/root_histogram_types.hpp"
#include "root4duckdb/reader/root_path.hpp"

#include <functional>
#include <memory>
#include <optional>

namespace duckdb::rootlake
{

class RootHistogramBinder final
{
  public:
    bool TryBind(TFile& file, const RootPath& requested_path,
                 std::optional<std::reference_wrapper<TObject>> exact_object, RootHistogramBinding& binding,
                 std::unique_ptr<TH1>& histogram) const;
};

} // namespace duckdb::rootlake

#endif
