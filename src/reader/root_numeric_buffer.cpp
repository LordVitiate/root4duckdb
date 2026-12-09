#include "root4duckdb/reader/root_numeric_buffer.hpp"

namespace duckdb::rootlake
{

size_t RootNumericBuffer::size() const
{
    return Visit([](const auto& values) { return values.size(); });
}

bool RootNumericBuffer::empty() const
{
    return size() == 0;
}

size_t RootNumericBuffer::max_size() const
{
    return Visit([](const auto& values) { return values.max_size(); });
}

size_t RootNumericBuffer::ValueWidth() const
{
    return Visit([](const auto& values) { return sizeof(typename std::decay_t<decltype(values)>::value_type); });
}

void RootNumericBuffer::clear()
{
    std::visit([](auto& values) { values.clear(); }, storage);
    placeholders_only = true;
}

void RootNumericBuffer::resize(size_t count)
{
    std::visit([&](auto& values) { values.resize(count); }, storage);
    if (!count)
    {
        placeholders_only = true;
    }
}

void RootNumericBuffer::swap(RootNumericBuffer& other) noexcept
{
    storage.swap(other.storage);
    std::swap(placeholders_only, other.placeholders_only);
}

void RootNumericBuffer::MoveRow(size_t target, size_t source)
{
    std::visit([&](auto& values) { values[target] = values[source]; }, storage);
}

void RootNumericBuffer::AppendPlaceholder()
{
    std::visit([](auto& values) { values.emplace_back(); }, storage);
}

void RootNumericBuffer::AppendScalar(const RootPrimitiveValue& value)
{
    switch (value.kind)
    {
    case RootPrimitiveKind::SIGNED:
        AppendNative(value.signed_value);
        return;
    case RootPrimitiveKind::UNSIGNED:
        AppendNative(value.unsigned_value);
        return;
    case RootPrimitiveKind::FLOATING:
        AppendNative(value.floating_value);
        return;
    }
    throw std::logic_error("ROOT numeric buffer received an invalid scalar kind");
}

void RootNumericBuffer::AppendBuffer(const RootNumericBuffer& other)
{
    if (this == &other)
    {
        throw std::invalid_argument("ROOT numeric buffer cannot append itself");
    }
    if (other.empty())
    {
        return;
    }
    other.Visit([&](const auto& source)
    {
        using T = typename std::decay_t<decltype(source)>::value_type;
        auto& target = Bind<T>();
        target.insert(target.end(), source.begin(), source.end());
    });
}

RootPrimitiveValue RootNumericBuffer::operator[](size_t index) const
{
    return Visit([&](const auto& values) { return MakeRootPrimitive(values[index]); });
}

} // namespace duckdb::rootlake
