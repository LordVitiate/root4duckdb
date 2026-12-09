#ifndef ROOT4DUCKDB_READER_ROOT_NUMERIC_BUFFER_HPP
#define ROOT4DUCKDB_READER_ROOT_NUMERIC_BUFFER_HPP

#include "root4duckdb/reader/root_primitive_value.hpp"

#include <cstddef>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

namespace duckdb::rootlake
{

/// Homogeneous numeric storage for one bound ROOT path.
class RootNumericBuffer final
{
  public:
    size_t size() const;
    bool empty() const;
    size_t max_size() const;
    size_t ValueWidth() const;
    void clear();
    void resize(size_t count);
    void swap(RootNumericBuffer& other) noexcept;
    void MoveRow(size_t target, size_t source);
    void AppendPlaceholder();
    void AppendScalar(const RootPrimitiveValue& value);
    void AppendBuffer(const RootNumericBuffer& other);
    RootPrimitiveValue operator[](size_t index) const;

    template <class T> std::vector<T>& Bind();
    template <class T> void AppendNative(T value);
    template <class Visitor> decltype(auto) Visit(Visitor&& visitor) const;

  private:
    using Storage = std::variant<std::vector<int8_t>, std::vector<uint8_t>, std::vector<int16_t>,
                                 std::vector<uint16_t>, std::vector<int32_t>, std::vector<uint32_t>,
                                 std::vector<int64_t>, std::vector<uint64_t>, std::vector<float>,
                                 std::vector<double>>;
    Storage storage = std::vector<double>{};
    bool placeholders_only = true;
};

} // namespace duckdb::rootlake

#include "root4duckdb/reader/root_numeric_buffer.tpp"

#endif
