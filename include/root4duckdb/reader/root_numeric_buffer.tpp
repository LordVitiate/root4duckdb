namespace duckdb::rootlake
{

template <class T> std::vector<T>& RootNumericBuffer::Bind()
{
    if (!std::holds_alternative<std::vector<T>>(storage))
    {
        if (!empty() && !placeholders_only)
        {
            throw std::logic_error("ROOT numeric buffer cannot change type while holding values");
        }
        storage = std::vector<T>(size());
    }
    placeholders_only = false;
    return std::get<std::vector<T>>(storage);
}

template <class T> void RootNumericBuffer::AppendNative(T value)
{
    Bind<T>().push_back(value);
}

template <class Visitor> decltype(auto) RootNumericBuffer::Visit(Visitor&& visitor) const
{
    return std::visit(std::forward<Visitor>(visitor), storage);
}

} // namespace duckdb::rootlake
