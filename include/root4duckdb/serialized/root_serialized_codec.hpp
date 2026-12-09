#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_CODEC_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_SERIALIZED_CODEC_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/serialized/root_selection_span_set.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

/// Primitive encodings supported by the basket codec.
enum class SerializedPrimitiveKind : uint8_t
{
    UNKNOWN = 0,
    BOOL,
    INT8,
    UINT8,
    INT16,
    UINT16,
    INT32,
    UINT32,
    INT64,
    UINT64,
    FLOAT32,
    FLOAT64
};

/// Maps ROOT primitive spelling to its serialized encoding.
SerializedPrimitiveKind ClassifySerializedPrimitive(const std::string& raw_type);

/// Fixed layout required to decode one serialized entry.
struct SerializedEntryLayout
{
    std::string value_type;
    SerializedPrimitiveKind primitive_kind = SerializedPrimitiveKind::UNKNOWN;
    uint32_t bytes_before_value_per_element = 0;
    uint32_t value_bytes = 0;
    uint64_t fixed_array_length = 1;
    std::vector<uint32_t> array_dimensions;
    size_t index_depth = 0;
};

/// Decodes one flattened primitive vector entry.
bool DecodeSerializedVectorEntry(const uint8_t* bytes, size_t entry_size, const SerializedEntryLayout& layout,
                                 uint64_t max_values_per_entry, uint32_t& observed_memberwise_header,
                                 std::vector<double>& values, std::vector<int32_t>& flat_indices,
                                 std::string& failure_reason, bool collect_indices = true,
                                 const SelectionSpanSet* selection = nullptr);
bool DecodeSerializedVectorEntry(const uint8_t* bytes, size_t entry_size, const SerializedEntryLayout& layout,
                                 uint64_t max_values_per_entry, uint32_t& observed_memberwise_header,
                                 RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                                 std::string& failure_reason, bool collect_indices = true,
                                 const SelectionSpanSet* selection = nullptr);

/// Decodes the member column after ROOT has parsed a possibly variable-size
/// collection/version header and returned the exact payload cursor.
bool DecodeSerializedVectorPayload(const uint8_t* bytes, size_t entry_size, size_t payload_offset, uint64_t count,
                                   const SerializedEntryLayout& layout, uint64_t max_values_per_entry,
                                   RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                                   std::string& failure_reason, bool collect_indices = true,
                                   const SelectionSpanSet* selection = nullptr);

/// Decodes a standalone version-9 or version-10 primitive STL vector with an exact entry frame.
bool DecodeSerializedPrimitiveVectorEntry(const uint8_t* bytes, size_t entry_size,
                                          const SerializedEntryLayout& layout, uint64_t max_values_per_entry,
                                          RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                                          std::string& failure_reason, bool collect_indices = true,
                                          const SelectionSpanSet* selection = nullptr);

/// Bounded byte-backed primitive pages. Source entry must outlive the cursor.
class SerializedVectorPageCursor final
{
  public:
    bool Open(const uint8_t* bytes, size_t entry_size, size_t payload_offset, uint64_t count,
              const SerializedEntryLayout& source_layout, std::string& failure_reason,
              const SelectionSpanSet* selection = nullptr);
    bool ReadPage(size_t maximum_rows, RootNumericBuffer& values, std::vector<int32_t>& flat_indices,
                  std::string& failure_reason, bool collect_indices = true);
    [[nodiscard]] bool HasMore() const noexcept;
    void Reset() noexcept;

  private:
    const uint8_t* projected = nullptr; // Owned by the pinned physical basket.
    SerializedEntryLayout layout;
    SerializedPrimitiveKind kind = SerializedPrimitiveKind::UNKNOWN;
    uint64_t value_count = 0;
    uint64_t next_value = 0;
    SelectionSpanSet selection = SelectionSpanSet::All();
};

/// Decodes a nested STL primitive member column located by ROOT actions.
bool DecodeSerializedNestedPrimitiveVectorColumn(const uint8_t* bytes, size_t entry_size, size_t column_offset,
                                                 uint64_t outer_count, const SerializedEntryLayout& layout,
                                                 uint64_t max_values_per_entry, std::vector<double>& values,
                                                 std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                                 bool collect_indices = true,
                                                 const SelectionSpanSet* selection = nullptr);
bool DecodeSerializedNestedPrimitiveVectorColumn(const uint8_t* bytes, size_t entry_size, size_t column_offset,
                                                 uint64_t outer_count, const SerializedEntryLayout& layout,
                                                 uint64_t max_values_per_entry, RootNumericBuffer& values,
                                                 std::vector<int32_t>& flat_indices, std::string& failure_reason,
                                                 bool collect_indices = true,
                                                 const SelectionSpanSet* selection = nullptr);

/// Compares serialized output against universal object decoding.
bool EqualDecodedValues(const std::vector<double>& left, const std::vector<int32_t>& left_indices,
                        const std::vector<double>& right, const std::vector<int32_t>& right_indices);
bool EqualDecodedValues(const RootNumericBuffer& left, const std::vector<int32_t>& left_indices,
                        const RootNumericBuffer& right, const std::vector<int32_t>& right_indices);

} // namespace duckdb::rootlake

#endif
