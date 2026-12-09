#ifndef ROOT4DUCKDB_READER_ROOT_OFFSET_TYPES_HPP
#define ROOT4DUCKDB_READER_ROOT_OFFSET_TYPES_HPP

#include "root4duckdb/reader/root_semantic_types.hpp"
#include "root4duckdb/serialized/root_selection_span_set.hpp"

namespace duckdb::rootlake
{

/// Derives flattened index names and signatures from a path.
/// @{
void AppendLevelIndexNames(const PathLevel& level, std::vector<std::string>& names);
std::string IndexSignature(const std::vector<PathLevel>& levels);
idx_t IndexDepth(const std::vector<PathLevel>& levels);
/// @}

/// Describes exactly one logical level below a semantic path.
bool DescribeSemanticPath(TClass* root_class, const ParsedPath& path, const std::string& raw_path,
                          std::vector<RootPathChild>& children);

/// Selects immediate primitive/string children for a relation prefix.
bool SelectSemanticPath(TClass* root_class, const ParsedPath& path, const std::string& raw_path,
                        SemanticPathSelection& selection);

} // namespace duckdb::rootlake

#endif
