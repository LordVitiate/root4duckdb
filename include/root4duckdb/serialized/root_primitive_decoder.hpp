#ifndef ROOT4DUCKDB_SERIALIZED_ROOT_PRIMITIVE_DECODER_HPP
#define ROOT4DUCKDB_SERIALIZED_ROOT_PRIMITIVE_DECODER_HPP

#include "root4duckdb/serialized/root_serialized_codec_utils.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <type_traits>

namespace duckdb::rootlake::serialized_codec
{

/// One type dispatch for a validated range of primitive values.
class PrimitiveDecoder final
{
  public:
    static uint32_t Width(SerializedPrimitiveKind kind);
    template <class Value> static bool DecodeOne(const uint8_t* bytes, SerializedPrimitiveKind kind, Value& value);
    template <class Output, class Group>
    static bool DecodeRange(SerializedPrimitiveKind kind, Output& values, Group&& group);

  private:
    template <class F> static bool Dispatch(SerializedPrimitiveKind kind, F&& f);
    template <SerializedPrimitiveKind KIND> static auto Read(const uint8_t* bytes);
    template <class T, class U> static T Signed(U bits);
};

template <class T> void ReserveGeometric(std::vector<T>& values, size_t required);

} // namespace duckdb::rootlake::serialized_codec

#include "root4duckdb/serialized/root_primitive_decoder.tpp"

#endif
