#ifndef ROOT4DUCKDB_CORE_ROOT_IO_DIAGNOSTIC_HPP
#define ROOT4DUCKDB_CORE_ROOT_IO_DIAGNOSTIC_HPP

#include "root4duckdb/core/root_diagnostic_types.hpp"
#include "root4duckdb/core/root_atomic_timing_scope.hpp"

namespace duckdb::rootlake
{

class RootIoDiagnostic final
{
  public:
    RootIoDiagnostic(const char* reader, TTree* tree, std::string path);
    ~RootIoDiagnostic() noexcept;
    RootIoDiagnostic(const RootIoDiagnostic&) = delete;
    RootIoDiagnostic& operator=(const RootIoDiagnostic&) = delete;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace duckdb::rootlake

#endif
