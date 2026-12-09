namespace duckdb::rootlake::serialized_codec
{

template <class T> T ReadBigEndian(const uint8_t* pointer)
{
    static_assert(std::is_unsigned_v<T> && (sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8));
    T value = 0;
    for (size_t i = 0; i < sizeof(T); ++i)
    {
        value = static_cast<T>((value << 8U) | static_cast<T>(pointer[i]));
    }
    return value;
}

} // namespace duckdb::rootlake::serialized_codec
