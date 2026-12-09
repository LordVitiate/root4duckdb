#ifndef ROOT4DUCKDB_READER_ROOT_SEMANTIC_TYPES_HPP
#define ROOT4DUCKDB_READER_ROOT_SEMANTIC_TYPES_HPP

#include "root4duckdb/reader/root_read_result.hpp"

#include "duckdb.hpp"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

class TBranch;
class TClass;

namespace duckdb::rootlake
{

/// Parsed logical path rooted at a persistent ROOT class.
struct ParsedPath
{
    std::string root_class;
    std::vector<std::string> fields;
};

/// Normalizes a logical ROOT path to its canonical slash form.
std::string NormalizePath(std::string path);
/// Parses a complete logical path that terminates at a value.
ParsedPath ParsePath(const std::string& raw_path);
/// Parses a logical path that may terminate at an object or container.
ParsedPath ParsePathPrefix(const std::string& raw_path);

std::string StripStd(std::string type);
std::string TrimType(std::string type);
std::string TemplatePrimaryName(const std::string& raw_type);
std::vector<std::string> TemplateArguments(const std::string& raw_type);
bool IsAssociativeContainerType(const std::string& raw_type);
bool IsContiguousVectorType(const std::string& raw_type);
bool ContiguousVectorPathEnabled();
bool IsPointerType(std::string raw_type);

/// Shape and primitive type of a fixed ROOT array.
struct FixedArrayTypeInfo
{
    std::string base_type;
    std::vector<uint32_t> dimensions;
    uint64_t length = 1;
};

FixedArrayTypeInfo ParseFixedArrayType(const std::string& raw_type);
std::string PrimitiveBaseType(const std::string& raw_type);
uint32_t PrimitiveTypeSize(const std::string& raw_type);
std::string ArrayDimensionsText(const std::vector<uint32_t>& dimensions);
bool IsPrimitiveType(const std::string& raw_type);
/// Resolves enum typedefs and other named basic fields from ROOT's persistent
/// streamer type code while preserving already-recognized primitive spelling.
std::string StreamerPrimitiveType(int type_code, const std::string& raw_type);
bool IsStringType(const std::string& raw_type);
std::string ExtractInnerType(const std::string& container_type);
LogicalType RootTypeToLogicalType(const std::string& raw_type);
LogicalType RootTypeToScanLogicalType(const std::string& raw_type, bool is_string, bool is_primitive);
bool IsLosslessDoubleBackedType(const std::string& raw_type);

/// One resolved semantic step through a ROOT object or container.
struct PathLevel
{
    std::string name;
    std::string type;
    int64_t offset_in_parent = -1;
    int64_t cumulative_offset = 0;
    bool is_primitive = false;
    bool is_string = false;
    bool is_pointer = false;
    bool is_container = false;
    bool is_fixed_array = false;
    uint64_t fixed_array_length = 0;
    uint32_t element_size = 0;
    std::vector<uint32_t> array_dimensions;
    TClass* klass = nullptr;
    TClass* element_class = nullptr;
    MemoryPrimitiveKind memory_kind = MemoryPrimitiveKind::UNKNOWN;
    bool value_is_primitive = false;
    bool value_is_string = false;
    bool value_is_tstring = false;
    uint32_t contiguous_stride = 0;
};

/// Resolves immutable memory-access metadata before event traversal.
void ResolvePathLevelAccess(PathLevel& level);

/// Enforces the public relation selector contract independently of storage format.
void RequireRelationTarget(const PathLevel& terminal, const std::string& canonical);

/// One immediate child returned by ROOT metadata browsing.
struct RootPhysicalMetadata
{
    std::string tree_name;
    std::string branch_name;
    std::string parent_branch;
    std::string branch_class;
    std::string clones_element_type;
    int64_t key_cycle = 0;
    int64_t tree_entries = 0;
    int64_t top_level_branch_count = 0;
    int64_t max_branch_depth = 0;
    int64_t branch_depth = 0;
    int64_t branch_entries = 0;
    int64_t compressed_bytes = 0;
    int64_t leaf_count = 0;
    bool has_subbranches = false;
};

struct RootPathChild
{
    std::string path;
    std::string name;
    std::string kind;
    std::string root_type;
    bool is_primitive = false;
    bool is_string = false;
    bool is_container = false;
    bool is_fixed_array = false;
    bool is_pointer = false;
    std::optional<RootPhysicalMetadata> physical;
};

/// Primitive children selected when binding a relation path.
struct SemanticPathSelection
{
    std::string bind_prefix;
    std::vector<std::string> primitive_paths;
    std::set<std::string> child_paths;
};

/// Physical branch selected for basket metadata and serialized decoding.
struct PhysicalBranchResolution
{
    TBranch* branch = nullptr;
    std::string mode;
};

} // namespace duckdb::rootlake

#endif
