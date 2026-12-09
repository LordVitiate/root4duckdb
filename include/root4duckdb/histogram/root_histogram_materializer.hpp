#ifndef ROOT4DUCKDB_HISTOGRAM_ROOT_HISTOGRAM_MATERIALIZER_HPP
#define ROOT4DUCKDB_HISTOGRAM_ROOT_HISTOGRAM_MATERIALIZER_HPP

#include "root4duckdb/histogram/root_histogram_types.hpp"
#include "root4duckdb/reader/root_scalar_actual.hpp"

#include <vector>

namespace duckdb::rootlake
{

class RootHistogramMaterializer final
{
  public:
    void MaterializeRow(const RootHistogramBinding& binding, TH1& histogram, uint64_t row,
                        std::vector<RootScalarActual>& values) const;
    void WriteActual(Vector& vector, idx_t row, const RootScalarActual& actual) const;
};

} // namespace duckdb::rootlake

#endif
