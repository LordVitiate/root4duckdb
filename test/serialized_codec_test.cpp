#include "root4duckdb/serialized/root_primitive_decoder.hpp"
#include "root4duckdb/index/root_index_basket_accumulator.hpp"
#include "root4duckdb/serialized/root_serialized_codec.hpp"
#include "root4duckdb/serialized/root_serialized_codec_utils.hpp"
#include "root4duckdb/serialized/root_selection_span_set.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using duckdb::rootlake::DecodeSerializedNestedPrimitiveVectorColumn;
using duckdb::rootlake::DecodeSerializedVectorEntry;
using duckdb::rootlake::DecodeSerializedVectorPayload;
using duckdb::rootlake::EqualDecodedValues;
using duckdb::rootlake::RootPrimitiveKind;
using duckdb::rootlake::RootPrimitiveValue;
using duckdb::rootlake::RootNumericBuffer;
using duckdb::rootlake::SerializedEntryLayout;
using duckdb::rootlake::SerializedVectorPageCursor;
using duckdb::rootlake::SelectionSpanSet;
using duckdb::rootlake::serialized_codec::CheckedByteCursor;

static void PutBE32(std::vector<uint8_t>& bytes, size_t offset, uint32_t value)
{
    bytes[offset + 0] = static_cast<uint8_t>(value >> 24U);
    bytes[offset + 1] = static_cast<uint8_t>(value >> 16U);
    bytes[offset + 2] = static_cast<uint8_t>(value >> 8U);
    bytes[offset + 3] = static_cast<uint8_t>(value);
}

static void PutBE16(std::vector<uint8_t>& bytes, size_t offset, uint16_t value)
{
    bytes[offset + 0] = static_cast<uint8_t>(value >> 8U);
    bytes[offset + 1] = static_cast<uint8_t>(value);
}

static void PutBE64(std::vector<uint8_t>& bytes, size_t offset, uint64_t value)
{
    PutBE32(bytes, offset, static_cast<uint32_t>(value >> 32U));
    PutBE32(bytes, offset + 4, static_cast<uint32_t>(value));
}

static std::vector<uint8_t> FloatEntry(uint32_t count, uint32_t prefix_per_element, const std::vector<float>& values,
                                       uint32_t header = 0x4009001EU)
{
    const size_t size = 12 + static_cast<size_t>(count) * prefix_per_element + values.size() * 4;
    std::vector<uint8_t> bytes(size, 0xA5);
    PutBE32(bytes, 0, 0x40000000U | static_cast<uint32_t>(size - 4));
    PutBE32(bytes, 4, header);
    PutBE32(bytes, 8, count);
    size_t offset = 12 + static_cast<size_t>(count) * prefix_per_element;
    for (const auto value : values)
    {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        PutBE32(bytes, offset, bits);
        offset += 4;
    }
    return bytes;
}

static std::vector<uint8_t> NestedShortColumn(size_t column_offset)
{
    // Three outer objects: {-1, 7}, {}, {8, 9, 10}. The bytes before and after
    // the framed target column stand in for other member-wise columns.
    const size_t column_size = 6 + (4 + 4) + 4 + (4 + 6);
    std::vector<uint8_t> bytes(column_offset + column_size + 3, 0xA5);
    PutBE32(bytes, column_offset, 0x40000000U | static_cast<uint32_t>(column_size - 4));
    PutBE16(bytes, column_offset + 4, 9);
    size_t cursor = column_offset + 6;
    PutBE32(bytes, cursor, 2);
    cursor += 4;
    PutBE16(bytes, cursor, 0xFFFFU);
    PutBE16(bytes, cursor + 2, 7);
    cursor += 4;
    PutBE32(bytes, cursor, 0);
    cursor += 4;
    PutBE32(bytes, cursor, 3);
    cursor += 4;
    PutBE16(bytes, cursor, 8);
    PutBE16(bytes, cursor + 2, 9);
    PutBE16(bytes, cursor + 4, 10);
    return bytes;
}

static void CheckNativeBasketStatistics()
{
    using duckdb::rootlake::RootIndexBasketAccumulator;
    using duckdb::rootlake::RootBloomBuilder;
    const auto check = [](auto sample)
    {
        using T = decltype(sample);
        RootNumericBuffer values;
        values.AppendNative(T{0});
        values.AppendNative(sample);
        RootIndexBasketAccumulator basket(64, 0.01, 0);
        basket.Add(values, true);
        const double expected = static_cast<double>(sample);
        assert(basket.value_count == 2 && basket.finite_count == 2);
        assert(basket.min_value == std::min(0.0, expected) && basket.max_value == std::max(0.0, expected));
        RootBloomBuilder oracle(64, 0.01);
        oracle.Add(0.0);
        oracle.Add(expected);
        assert(basket.bloom.SerializeAndRelease() == oracle.SerializeAndRelease());
    };
    check(int8_t{-128});
    check(uint8_t{255});
    check(int16_t{-32768});
    check(uint16_t{65535});
    check(std::numeric_limits<int32_t>::min());
    check(std::numeric_limits<uint32_t>::max());
    check(std::numeric_limits<int64_t>::min());
    check(std::numeric_limits<uint64_t>::max());
    check(float{1.25});
    check(double{-3.75});

    RootNumericBuffer values;
    values.AppendNative(-0.0);
    values.AppendNative(0.0);
    values.AppendNative(std::numeric_limits<double>::quiet_NaN());
    values.AppendNative(std::numeric_limits<double>::infinity());
    values.AppendNative(-std::numeric_limits<double>::infinity());
    RootIndexBasketAccumulator basket(0, 0.01, 0);
    basket.Add(values, true);
    basket.Add(values, true);
    assert(basket.value_count == 10 && basket.finite_count == 4 && basket.nan_count == 2);
    assert(basket.pos_inf_count == 2 && basket.neg_inf_count == 2);
    assert(std::signbit(basket.min_value) && std::signbit(basket.max_value));
    assert(basket.bloom.SerializeAndRelease().empty());
    RootIndexBasketAccumulator count_only(64, 0.01, 0);
    count_only.Add(values, false);
    values.clear();
    count_only.Add(values, true);
    assert(count_only.value_count == 5 && count_only.finite_count == 0 && count_only.nan_count == 0);
    assert(count_only.pos_inf_count == 0 && count_only.neg_inf_count == 0);
    assert(count_only.bloom.SerializeAndRelease().empty());
}

static void CheckNativeDecoder()
{
    using duckdb::rootlake::SerializedPrimitiveKind;
    using duckdb::rootlake::serialized_codec::PrimitiveDecoder;
    using duckdb::rootlake::serialized_codec::PrimitiveWidth;
    const auto check = [](SerializedPrimitiveKind kind, uint64_t bits, const RootPrimitiveValue& expected)
    {
        const auto width = PrimitiveWidth(kind);
        std::vector<uint8_t> bytes(18 + 2 * width);
        PutBE32(bytes, 0, 0x40000000U | static_cast<uint32_t>(bytes.size() - 4));
        PutBE16(bytes, 4, 9);
        PutBE32(bytes, 6, 1);
        PutBE32(bytes, 10 + width, 0);
        PutBE32(bytes, 14 + width, 1);
        for (uint32_t i = 0; i < width; ++i)
        {
            const auto byte = static_cast<uint8_t>(bits >> (8 * (width - i - 1)));
            bytes[10 + i] = byte;
            bytes[18 + width + i] = byte;
        }
        SerializedEntryLayout layout;
        layout.primitive_kind = kind;
        layout.value_bytes = width;
        layout.index_depth = 2;
        RootNumericBuffer native;
        std::vector<double> doubles;
        std::vector<int32_t> indices;
        std::string reason;
        assert(DecodeSerializedNestedPrimitiveVectorColumn(bytes.data(), bytes.size(), 0, 3, layout,
                                                           3, native, indices, reason));
        assert(native.size() == 2 && native.ValueWidth() == width);
        assert((indices == std::vector<int32_t>{0, 0, 2, 0}));
        for (size_t i = 0; i < native.size(); ++i)
        {
            const auto value = native[i];
            assert(value.kind == expected.kind && value.signed_value == expected.signed_value &&
                   value.unsigned_value == expected.unsigned_value);
            assert(value.floating_value == expected.floating_value ||
                   (std::isnan(value.floating_value) && std::isnan(expected.floating_value)));
            if (expected.floating_value == 0.0)
            {
                assert(std::signbit(value.floating_value) == std::signbit(expected.floating_value));
            }
        }
        assert(DecodeSerializedNestedPrimitiveVectorColumn(bytes.data(), bytes.size(), 0, 3, layout,
                                                           3, doubles, indices, reason));
        assert(doubles.size() == 2);
        for (const auto value : doubles)
        {
            assert(value == expected.AsDouble() || (std::isnan(value) && std::isnan(expected.AsDouble())));
            if (expected.AsDouble() == 0.0)
            {
                assert(std::signbit(value) == std::signbit(expected.AsDouble()));
            }
        }
        const auto selected = SelectionSpanSet::FromCoordinates({{2, 0}});
        assert(DecodeSerializedNestedPrimitiveVectorColumn(bytes.data(), bytes.size(), 0, 3, layout,
                                                           3, native, indices, reason, true, &selected));
        assert(native.size() == 1 && (indices == std::vector<int32_t>{2, 0}));
        RootNumericBuffer copy;
        copy.AppendBuffer(native);
        assert(copy.size() == 1 && copy.ValueWidth() == width);
    };
    check(SerializedPrimitiveKind::BOOL, 255, RootPrimitiveValue::Unsigned(1));
    check(SerializedPrimitiveKind::INT8, 0x80, RootPrimitiveValue::Signed(-128));
    check(SerializedPrimitiveKind::UINT8, 0xff, RootPrimitiveValue::Unsigned(255));
    check(SerializedPrimitiveKind::INT16, 0x8000, RootPrimitiveValue::Signed(-32768));
    check(SerializedPrimitiveKind::UINT16, 0xffff, RootPrimitiveValue::Unsigned(65535));
    check(SerializedPrimitiveKind::INT32, 0x80000000ULL, RootPrimitiveValue::Signed(-2147483647LL - 1));
    check(SerializedPrimitiveKind::UINT32, 0xffffffffULL, RootPrimitiveValue::Unsigned(0xffffffffULL));
    check(SerializedPrimitiveKind::INT64, 0x8000000000000000ULL,
          RootPrimitiveValue::Signed(std::numeric_limits<int64_t>::min()));
    check(SerializedPrimitiveKind::UINT64, 0xffffffffffffffffULL,
          RootPrimitiveValue::Unsigned(std::numeric_limits<uint64_t>::max()));
    check(SerializedPrimitiveKind::FLOAT32, 0x80000000, RootPrimitiveValue::Floating(-0.0));
    check(SerializedPrimitiveKind::FLOAT32, 0x3fa00000, RootPrimitiveValue::Floating(1.25));
    check(SerializedPrimitiveKind::FLOAT64, 0x7ff0000000000000ULL,
          RootPrimitiveValue::Floating(std::numeric_limits<double>::infinity()));
    check(SerializedPrimitiveKind::FLOAT64, 0x7ff8000000000000ULL,
          RootPrimitiveValue::Floating(std::numeric_limits<double>::quiet_NaN()));
    RootNumericBuffer placeholders;
    placeholders.AppendPlaceholder();
    placeholders.AppendNative(uint16_t{65535});
    assert(placeholders.ValueWidth() == 2 && placeholders.size() == 2);
    assert(placeholders[0].AsUnsigned() == 0 && placeholders[1].AsUnsigned() == 65535);
    placeholders.MoveRow(0, 1);
    placeholders.resize(1);
    assert(placeholders[0].AsUnsigned() == 65535);
    bool rejected = false;
    try
    {
        placeholders.AppendNative(1.25);
    }
    catch (const std::logic_error&)
    {
        rejected = true;
    }
    assert(rejected && placeholders.size() == 1 && placeholders[0].AsUnsigned() == 65535);
    placeholders.clear();
    placeholders.AppendNative(float{1.25});
    assert(placeholders.ValueWidth() == 4 && placeholders[0].AsDouble() == 1.25);
    std::vector<int32_t> reserved;
    duckdb::rootlake::serialized_codec::ReserveGeometric(reserved, 32);
    const auto capacity = reserved.capacity();
    duckdb::rootlake::serialized_codec::ReserveGeometric(reserved, capacity + 1);
    assert(reserved.capacity() >= capacity * 2);
    double sentinel = 9.0;
    assert(!PrimitiveDecoder::DecodeOne(nullptr, SerializedPrimitiveKind::UNKNOWN, sentinel) && sentinel == 9.0);
}

int main()
{
    CheckNativeDecoder();
    {
        using duckdb::rootlake::DecodeSerializedPrimitiveVectorEntry;
        SerializedEntryLayout layout;
        layout.value_type = "float";
        layout.value_bytes = 4;
        layout.index_depth = 1;
        RootNumericBuffer values;
        std::vector<int32_t> indices;
        std::string reason;
        const std::vector<uint8_t> empty{0x40, 0, 0, 6, 0, 9, 0, 0, 0, 0};
        const std::vector<uint8_t> filled{0x40, 0, 0, 14, 0, 9, 0, 0, 0, 2,
                                          0x3f, 0x80, 0, 0, 0xc0, 0, 0, 0};
        assert(DecodeSerializedPrimitiveVectorEntry(empty.data(), empty.size(), layout, 2, values, indices, reason));
        assert(values.empty() && indices.empty());
        assert(DecodeSerializedPrimitiveVectorEntry(filled.data(), filled.size(), layout, 2,
                                                    values, indices, reason));
        assert(values.size() == 2 && values[0].AsDouble() == 1 && values[1].AsDouble() == -2);
        assert((indices == std::vector<int32_t>{0, 1}));
        const auto selection = SelectionSpanSet::FromCoordinates({{1}});
        assert(DecodeSerializedPrimitiveVectorEntry(filled.data(), filled.size(), layout, 2,
                                                    values, indices, reason, true, &selection));
        assert(values.size() == 1 && values[0].AsDouble() == -2 && indices == std::vector<int32_t>{1});
        assert(!DecodeSerializedPrimitiveVectorEntry(filled.data(), filled.size(), layout, 1,
                                                     values, indices, reason));
        for (size_t n = 0; n < filled.size(); ++n)
        {
            assert(!DecodeSerializedPrimitiveVectorEntry(filled.data(), n, layout, 2, values, indices, reason));
        }
        auto current_empty = empty;
        auto current_filled = filled;
        current_empty[5] = current_filled[5] = 10;
        assert(DecodeSerializedPrimitiveVectorEntry(current_empty.data(), current_empty.size(), layout, 2,
                                                    values, indices, reason));
        assert(values.empty() && indices.empty());
        assert(DecodeSerializedPrimitiveVectorEntry(current_filled.data(), current_filled.size(), layout, 2,
                                                    values, indices, reason, true, &selection));
        assert(values.size() == 1 && values[0].AsDouble() == -2 && indices == std::vector<int32_t>{1});
        assert(!DecodeSerializedPrimitiveVectorEntry(current_filled.data(), current_filled.size() - 1, layout, 2,
                                                     values, indices, reason));
        auto bad = filled;
        bad[5] = 11;
        assert(!DecodeSerializedPrimitiveVectorEntry(bad.data(), bad.size(), layout, 2, values, indices, reason));
        bad = filled;
        bad[5] = 8;
        assert(!DecodeSerializedPrimitiveVectorEntry(bad.data(), bad.size(), layout, 2, values, indices, reason));
        bad = filled;
        bad[9] = 3;
        assert(!DecodeSerializedPrimitiveVectorEntry(bad.data(), bad.size(), layout, 3, values, indices, reason));
    }
    CheckNativeBasketStatistics();
    RootPrimitiveValue decoded = RootPrimitiveValue::Signed(-7);
    const uint8_t f32_bytes[] = {0x3f, 0x80, 0, 0};
    const uint8_t u64_bytes[] = {0, 0, 0, 0, 0, 0, 0, 42};
    assert(duckdb::rootlake::serialized_codec::DecodePrimitiveExact(
        f32_bytes, duckdb::rootlake::SerializedPrimitiveKind::FLOAT32, decoded));
    assert(decoded.kind == RootPrimitiveKind::FLOATING && decoded.floating_value == 1.0);
    assert(decoded.signed_value == 0 && decoded.unsigned_value == 0);
    assert(duckdb::rootlake::serialized_codec::DecodePrimitiveExact(
        u64_bytes, duckdb::rootlake::SerializedPrimitiveKind::UINT64, decoded));
    assert(decoded.kind == RootPrimitiveKind::UNSIGNED && decoded.unsigned_value == 42);
    assert(decoded.signed_value == 0 && decoded.floating_value == 0.0);
    const std::vector<uint8_t> cursor_bytes{0x01, 0x02, 0x03, 0x04, 0x05};
    CheckedByteCursor checked_cursor(cursor_bytes.data(), cursor_bytes.size());
    uint32_t cursor_u32 = 0;
    assert(checked_cursor.ReadBE32(cursor_u32));
    assert(cursor_u32 == 0x01020304U);
    assert(checked_cursor.Remaining() == 1);
    assert(!checked_cursor.ReadBE32(cursor_u32));
    assert(checked_cursor.Remaining() == 1);
    uint8_t cursor_u8 = 0;
    assert(checked_cursor.ReadU8(cursor_u8));
    assert(cursor_u8 == 0x05U);
    assert(!checked_cursor.Skip(1));

    SerializedEntryLayout scalar;
    scalar.value_type = "Float_t";
    scalar.bytes_before_value_per_element = 10;
    scalar.value_bytes = 4;
    scalar.fixed_array_length = 1;
    scalar.index_depth = 1;

    auto entry = FloatEntry(2, 10, {12.0F, 59.5F});
    uint32_t observed_header = 0;
    std::vector<double> values;
    std::vector<int32_t> indices;
    std::string reason;
    assert(
        DecodeSerializedVectorEntry(entry.data(), entry.size(), scalar, 100, observed_header, values, indices, reason));
    assert((values == std::vector<double>{12.0, 59.5}));
    assert((indices == std::vector<int32_t>{0, 1}));
    assert(reason.empty());

    SerializedEntryLayout header_layout = scalar;
    header_layout.bytes_before_value_per_element = 0;
    std::vector<float> header_values;
    for (int i = 0; i < 11; ++i) header_values.push_back(static_cast<float>(i));
    const auto header_entry = FloatEntry(11, 0, header_values);
    const auto index_nine = SelectionSpanSet::All().RestrictAxis(0, {{9, 10}});
    RootNumericBuffer selected_values;
    std::vector<int32_t> selected_indices;
    assert(DecodeSerializedVectorEntry(header_entry.data(), header_entry.size(), header_layout, 11, observed_header,
                                       selected_values, selected_indices, reason, true, &index_nine));
    assert(selected_values.size() == 1 && selected_values[0].AsDouble() == 9.0);
    assert((selected_indices == std::vector<int32_t>{9}));
    SerializedVectorPageCursor page;
    assert(page.Open(header_entry.data(), header_entry.size(), 12, 11, header_layout, reason, &index_nine));
    assert(page.ReadPage(2048, selected_values, selected_indices, reason, true));
    assert(selected_values.size() == 1 && selected_values[0].AsDouble() == 9.0);
    assert((selected_indices == std::vector<int32_t>{9}));
    assert(!page.ReadPage(2048, selected_values, selected_indices, reason, true));
    page.Reset();

    // ROOT version/checksum headers are not universally 12 bytes.  Once ROOT
    // has parsed the frame, the arithmetic decoder must honor its exact
    // payload cursor rather than guessing a fixed header size.
    std::vector<uint8_t> shifted_payload(24, 0xA5);
    uint32_t first_bits = 0;
    uint32_t second_bits = 0;
    const float first_value = 12.0F;
    const float second_value = 59.5F;
    std::memcpy(&first_bits, &first_value, sizeof(first_bits));
    std::memcpy(&second_bits, &second_value, sizeof(second_bits));
    PutBE32(shifted_payload, 16, first_bits);
    PutBE32(shifted_payload, 20, second_bits);
    SerializedEntryLayout shifted_layout = scalar;
    shifted_layout.bytes_before_value_per_element = 0;
    RootNumericBuffer shifted_values;
    assert(DecodeSerializedVectorPayload(shifted_payload.data(), shifted_payload.size(), 16, 2, shifted_layout, 100,
                                         shifted_values, indices, reason));
    assert(shifted_values.size() == 2);
    assert(shifted_values[0].floating_value == 12.0);
    assert(shifted_values[1].floating_value == 59.5);
    const auto only_second = SelectionSpanSet::FromCoordinates({{1}});
    assert(DecodeSerializedVectorPayload(shifted_payload.data(), shifted_payload.size(), 16, 2, shifted_layout, 100,
                                         shifted_values, indices, reason, true, &only_second));
    assert(shifted_values.size() == 1 && shifted_values[0].AsDouble() == 59.5);
    assert((indices == std::vector<int32_t>{1}));

    observed_header = 0;
    assert(DecodeSerializedVectorEntry(entry.data(), entry.size(), scalar, 100, observed_header, values, indices,
                                       reason, false));
    assert((values == std::vector<double>{12.0, 59.5}));
    assert(indices.empty());

    // Check that the cursor resumes within the original ROOT byte buffer,
    // without allocating an entry-wide decoded vector.
    SerializedVectorPageCursor pager;
    RootNumericBuffer page_values;
    std::vector<int32_t> page_indices;
    assert(pager.Open(shifted_payload.data(), shifted_payload.size(), 16, 2, shifted_layout, reason));
    assert(pager.ReadPage(1, page_values, page_indices, reason));
    assert(page_values.size() == 1 && page_values[0].AsDouble() == 12.0);
    assert((page_indices == std::vector<int32_t>{0}));
    assert(pager.HasMore());
    assert(pager.ReadPage(1, page_values, page_indices, reason));
    assert(page_values.size() == 1 && page_values[0].AsDouble() == 59.5);
    assert((page_indices == std::vector<int32_t>{1}));
    assert(!pager.HasMore());
    assert(!pager.ReadPage(1, page_values, page_indices, reason));
    assert(pager.Open(shifted_payload.data(), shifted_payload.size(), 16, 2, shifted_layout, reason, &only_second));
    assert(pager.ReadPage(1, page_values, page_indices, reason));
    assert(page_values.size() == 1 && page_values[0].AsDouble() == 59.5);
    assert((page_indices == std::vector<int32_t>{1}));
    assert(!pager.HasMore());
    for (const uint32_t count : {99U, 100U, 101U, 4099U})
    {
        std::vector<float> source(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            source[i] = static_cast<float>(i);
        }
        const auto packed = FloatEntry(count, 0, source);
        assert(pager.Open(packed.data(), packed.size(), 12, count, shifted_layout, reason));
        uint64_t consumed = 0;
        while (pager.ReadPage(113, page_values, page_indices, reason))
        {
            assert(page_values.size() <= 113 && page_indices.size() == page_values.size());
            for (size_t i = 0; i < page_values.size(); ++i)
            {
                assert(page_values[i].AsDouble() == static_cast<double>(consumed + i));
                assert(page_indices[i] == static_cast<int32_t>(consumed + i));
            }
            consumed += page_values.size();
        }
        assert(consumed == count);
    }
    assert(!pager.Open(shifted_payload.data(), 18, 16, 2, shifted_layout, reason));
    assert(!reason.empty());
    pager.Reset();

    auto empty_entry = FloatEntry(0, 10, {});
    observed_header = 0;
    assert(DecodeSerializedVectorEntry(empty_entry.data(), empty_entry.size(), scalar, 100, observed_header, values,
                                       indices, reason));
    assert(values.empty() && indices.empty());

    auto bad_count = entry;
    PutBE32(bad_count, 0, 0x40000001U);
    assert(!DecodeSerializedVectorEntry(bad_count.data(), bad_count.size(), scalar, 100, observed_header, values,
                                        indices, reason));
    assert(!reason.empty());

    auto changed_header = FloatEntry(2, 10, {12.0F, 59.5F}, 0x4009001FU);
    assert(!DecodeSerializedVectorEntry(changed_header.data(), changed_header.size(), scalar, 100, observed_header,
                                        values, indices, reason));

    SerializedEntryLayout fixed_array;
    fixed_array.value_type = "float";
    fixed_array.value_bytes = 4;
    fixed_array.fixed_array_length = 2;
    fixed_array.array_dimensions = {2};
    fixed_array.index_depth = 2;
    auto array_entry = FloatEntry(2, 0, {1.0F, 1.5F, 2.0F, 2.5F});
    observed_header = 0;
    assert(DecodeSerializedVectorEntry(array_entry.data(), array_entry.size(), fixed_array, 100, observed_header,
                                       values, indices, reason));
    assert((indices == std::vector<int32_t>{0, 0, 0, 1, 1, 0, 1, 1}));
    const auto selected_array = SelectionSpanSet::FromCoordinates({{1, 0}});
    assert(DecodeSerializedVectorEntry(array_entry.data(), array_entry.size(), fixed_array, 100, observed_header,
                                       shifted_values, indices, reason, true, &selected_array));
    assert(shifted_values.size() == 1 && shifted_values[0].AsDouble() == 2.0);
    assert((indices == std::vector<int32_t>{1, 0}));
    // A page boundary can occur inside a fixed array or across objects.
    assert(pager.Open(array_entry.data(), array_entry.size(), 12, 2, fixed_array, reason));
    assert(pager.ReadPage(3, page_values, page_indices, reason));
    assert(page_values.size() == 3 && page_values[2].AsDouble() == 2.0);
    assert((page_indices == std::vector<int32_t>{0, 0, 0, 1, 1, 0}));
    assert(pager.ReadPage(3, page_values, page_indices, reason));
    assert(page_values.size() == 1 && page_values[0].AsDouble() == 2.5);
    assert((page_indices == std::vector<int32_t>{1, 1}));
    assert(!pager.HasMore());
    assert(!DecodeSerializedVectorEntry(array_entry.data(), array_entry.size(), fixed_array, 3, observed_header, values,
                                        indices, reason));

    SerializedEntryLayout signed_int;
    signed_int.value_type = "Int_t";
    signed_int.value_bytes = 4;
    signed_int.fixed_array_length = 1;
    signed_int.index_depth = 1;
    std::vector<uint8_t> int_entry(20, 0);
    PutBE32(int_entry, 0, 0x40000000U | 16U);
    PutBE32(int_entry, 4, 0x4009001EU);
    PutBE32(int_entry, 8, 2);
    PutBE32(int_entry, 12, 0xFFFFFFFFU);
    PutBE32(int_entry, 16, 42);
    observed_header = 0;
    assert(DecodeSerializedVectorEntry(int_entry.data(), int_entry.size(), signed_int, 100, observed_header, values,
                                       indices, reason));
    assert((values == std::vector<double>{-1.0, 42.0}));

    SerializedEntryLayout double_layout;
    double_layout.value_type = "Double_t";
    double_layout.value_bytes = 8;
    double_layout.fixed_array_length = 1;
    double_layout.index_depth = 1;
    std::vector<uint8_t> double_entry(20, 0);
    PutBE32(double_entry, 0, 0x40000000U | 16U);
    PutBE32(double_entry, 4, 0x4009001EU);
    PutBE32(double_entry, 8, 1);
    double expected_double = -17.25;
    uint64_t double_bits = 0;
    std::memcpy(&double_bits, &expected_double, sizeof(double_bits));
    PutBE64(double_entry, 12, double_bits);
    observed_header = 0;
    assert(DecodeSerializedVectorEntry(double_entry.data(), double_entry.size(), double_layout, 100, observed_header,
                                       values, indices, reason));
    assert((values == std::vector<double>{expected_double}));

    SerializedEntryLayout int64_layout;
    int64_layout.value_type = "Long64_t";
    int64_layout.value_bytes = 8;
    int64_layout.fixed_array_length = 1;
    int64_layout.index_depth = 1;
    std::vector<uint8_t> int64_entry(20, 0);
    PutBE32(int64_entry, 0, 0x40000000U | 16U);
    PutBE32(int64_entry, 4, 0x4009001EU);
    PutBE32(int64_entry, 8, 1);
    PutBE64(int64_entry, 12, 0x0020000000000001ULL);
    RootNumericBuffer exact_values;
    observed_header = 0;
    assert(DecodeSerializedVectorEntry(int64_entry.data(), int64_entry.size(), int64_layout, 100, observed_header,
                                       exact_values, indices, reason));
    assert(exact_values.size() == 1);
    assert(exact_values[0].kind == RootPrimitiveKind::SIGNED);
    assert(exact_values[0].signed_value == 9007199254740993LL);
    assert(pager.Open(int64_entry.data(), int64_entry.size(), 12, 1, int64_layout, reason));
    assert(pager.ReadPage(1, page_values, page_indices, reason));
    assert(page_values[0].kind == RootPrimitiveKind::SIGNED);
    assert(page_values[0].signed_value == 9007199254740993LL);

    auto uint64_layout = int64_layout;
    uint64_layout.value_type = "ULong64_t";
    std::vector<uint8_t> uint64_entry = int64_entry;
    PutBE64(uint64_entry, 12, 0xFFFFFFFFFFFFFFF0ULL);
    observed_header = 0;
    assert(DecodeSerializedVectorEntry(uint64_entry.data(), uint64_entry.size(), uint64_layout, 100, observed_header,
                                       exact_values, indices, reason));
    assert(exact_values.size() == 1);
    assert(exact_values[0].kind == RootPrimitiveKind::UNSIGNED);
    assert(exact_values[0].unsigned_value == 0xFFFFFFFFFFFFFFF0ULL);

    auto bad_dimensions = fixed_array;
    bad_dimensions.array_dimensions = {3};
    assert(!DecodeSerializedVectorEntry(array_entry.data(), array_entry.size(), bad_dimensions, 100, observed_header,
                                        values, indices, reason));

    SerializedEntryLayout nested_short;
    nested_short.value_type = "short";
    nested_short.value_bytes = 2;
    nested_short.fixed_array_length = 1;
    nested_short.index_depth = 2;
    constexpr size_t nested_offset = 17;
    auto nested_entry = NestedShortColumn(nested_offset);
    assert(DecodeSerializedNestedPrimitiveVectorColumn(nested_entry.data(), nested_entry.size(), nested_offset, 3,
                                                       nested_short, 100, values, indices, reason));
    assert((values == std::vector<double>{-1.0, 7.0, 8.0, 9.0, 10.0}));
    assert((indices == std::vector<int32_t>{0, 0, 0, 1, 2, 0, 2, 1, 2, 2}));
    const auto selected_nested = SelectionSpanSet::FromCoordinates({{2, 1}});
    assert(DecodeSerializedNestedPrimitiveVectorColumn(nested_entry.data(), nested_entry.size(), nested_offset, 3,
                                                       nested_short, 100, exact_values, indices, reason, true,
                                                       &selected_nested));
    assert(exact_values.size() == 1 && exact_values[0].AsSigned() == 9);
    assert((indices == std::vector<int32_t>{2, 1}));
    assert(reason.empty());
    assert(DecodeSerializedNestedPrimitiveVectorColumn(nested_entry.data(), nested_entry.size(), nested_offset, 3,
                                                       nested_short, 100, exact_values, indices, reason));
    assert(exact_values.size() == 5 && exact_values[0].AsSigned() == -1 && exact_values[4].AsSigned() == 10);
    assert((indices == std::vector<int32_t>{0, 0, 0, 1, 2, 0, 2, 1, 2, 2}));
    assert(DecodeSerializedNestedPrimitiveVectorColumn(nested_entry.data(), nested_entry.size(), nested_offset, 3,
                                                       nested_short, 100, exact_values, indices, reason, false));
    assert(exact_values.size() == 5 && indices.empty());

    assert(DecodeSerializedNestedPrimitiveVectorColumn(nested_entry.data(), nested_entry.size(), nested_offset, 3,
                                                       nested_short, 100, values, indices, reason, false));
    assert((values == std::vector<double>{-1.0, 7.0, 8.0, 9.0, 10.0}));
    assert(indices.empty());

    assert(!DecodeSerializedNestedPrimitiveVectorColumn(nested_entry.data(), nested_entry.size(), nested_offset, 3,
                                                        nested_short, 4, values, indices, reason));
    auto negative_inner_count = nested_entry;
    PutBE32(negative_inner_count, nested_offset + 6, 0xFFFFFFFFU);
    assert(!DecodeSerializedNestedPrimitiveVectorColumn(negative_inner_count.data(), negative_inner_count.size(),
                                                        nested_offset, 3, nested_short, 100, values, indices, reason));
    auto truncated_nested = nested_entry;
    PutBE32(truncated_nested, nested_offset, 0x40000000U | static_cast<uint32_t>(nested_entry.size()));
    assert(!DecodeSerializedNestedPrimitiveVectorColumn(truncated_nested.data(), truncated_nested.size(), nested_offset,
                                                        3, nested_short, 100, values, indices, reason));
    auto undersized_nested_frame = nested_entry;
    PutBE32(undersized_nested_frame, nested_offset, 0x40000000U);
    assert(!DecodeSerializedNestedPrimitiveVectorColumn(undersized_nested_frame.data(), undersized_nested_frame.size(),
                                                        nested_offset, 3, nested_short, 100, values, indices, reason));
    auto wrong_nested_shape = nested_short;
    wrong_nested_shape.index_depth = 1;
    assert(!DecodeSerializedNestedPrimitiveVectorColumn(nested_entry.data(), nested_entry.size(), nested_offset, 3,
                                                        wrong_nested_shape, 100, values, indices, reason));

    // CERT: converting an out-of-range or non-finite floating value to an
    // integer is undefined. An invalid ROOT value must fail predictably.
    const auto rejects_integer_conversion = [](const RootPrimitiveValue& value, bool signed_target)
    {
        try
        {
            if (signed_target)
            {
                (void)value.AsSigned();
            }
            else
            {
                (void)value.AsUnsigned();
            }
        }
        catch (const std::out_of_range&)
        {
            return true;
        }
        return false;
    };
    const auto infinity = std::numeric_limits<double>::infinity();
    const auto nan_value = std::numeric_limits<double>::quiet_NaN();
    assert(rejects_integer_conversion(RootPrimitiveValue::Floating(nan_value), true));
    assert(rejects_integer_conversion(RootPrimitiveValue::Floating(infinity), false));
    assert(rejects_integer_conversion(RootPrimitiveValue::Floating(-1.0), false));
    assert(rejects_integer_conversion(RootPrimitiveValue::Floating(std::ldexp(1.0, 63)), true));
    assert(rejects_integer_conversion(RootPrimitiveValue::Floating(std::ldexp(1.0, 64)), false));
    assert(rejects_integer_conversion(RootPrimitiveValue::Unsigned(1ULL << 63), true));
    assert(RootPrimitiveValue::Floating(-1.75).AsSigned() == -1);
    assert(RootPrimitiveValue::Floating(42.75).AsUnsigned() == 42);
    assert(RootPrimitiveValue::Unsigned(static_cast<uint64_t>(std::numeric_limits<int64_t>::max())).AsSigned() ==
           std::numeric_limits<int64_t>::max());

    // The direct reader and dataset reader must share exact narrowing rules.
    assert(RootPrimitiveValue::Signed(127).AsInteger<int8_t>() == 127);
    assert(RootPrimitiveValue::Unsigned(255).AsInteger<uint8_t>() == 255);
    bool narrow_rejected = false;
    try
    {
        (void)RootPrimitiveValue::Signed(128).AsInteger<int8_t>();
    }
    catch (const std::out_of_range&)
    {
        narrow_rejected = true;
    }
    assert(narrow_rejected);
    narrow_rejected = false;
    try
    {
        (void)RootPrimitiveValue::Unsigned(256).AsInteger<uint8_t>();
    }
    catch (const std::out_of_range&)
    {
        narrow_rejected = true;
    }
    assert(narrow_rejected);
    assert(RootPrimitiveValue::Floating(1.25).AsFloat() == 1.25f);
    bool float_rejected = false;
    try
    {
        (void)RootPrimitiveValue::Floating(std::ldexp(1.0, 128)).AsFloat();
    }
    catch (const std::out_of_range&)
    {
        float_rejected = true;
    }
    assert(float_rejected);

    const double nan = std::numeric_limits<double>::quiet_NaN();
    assert(EqualDecodedValues({nan, 1.0}, {0, 1}, {nan, 1.0}, {0, 1}));
    assert(!EqualDecodedValues(std::vector<double>{1.0}, {0}, std::vector<double>{2.0}, {0}));

    std::cout << "serialized codec: OK\n";
    return 0;
}
