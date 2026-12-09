#ifndef ROOT4DUCKDB_CORE_ROOT_DEBUG_HPP
#define ROOT4DUCKDB_CORE_ROOT_DEBUG_HPP

#include "root4duckdb/core/root_debug_operation_scope.hpp"
#include "root4duckdb/core/root_debug_lifetime_sentinel.hpp"

#include <string>
#include <vector>

namespace duckdb
{

/// Reports whether stage-level diagnostics are enabled.
bool RootDebugEnabled();
/// Reports whether per-entry diagnostics are enabled.
bool RootDebugVerboseEnabled();
/// Emits one structured diagnostic event when enabled.
void RootDebug(const char* stage, const std::string& message);
/// Joins semantic path components for diagnostics.
std::string JoinDebugFields(const std::vector<std::string>& fields);

/// Formats a pointer without exposing template implementation in the header.
std::string RootPointer(const void* pointer);

} // namespace duckdb

#endif
