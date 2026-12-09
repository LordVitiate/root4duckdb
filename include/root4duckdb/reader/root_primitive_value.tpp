namespace duckdb::rootlake
{

template <class T>
RootPrimitiveValue MakeRootPrimitive(T value) noexcept
{
    static_assert(std::is_arithmetic_v<T>);
    if constexpr (std::is_floating_point_v<T>)
    {
        return {RootPrimitiveKind::FLOATING, 0, 0, static_cast<double>(value)};
    }
    else if constexpr (std::is_signed_v<T>)
    {
        return {RootPrimitiveKind::SIGNED, static_cast<int64_t>(value), 0, 0.0};
    }
    else
    {
        return {RootPrimitiveKind::UNSIGNED, 0, static_cast<uint64_t>(value), 0.0};
    }
}

} // namespace duckdb::rootlake
