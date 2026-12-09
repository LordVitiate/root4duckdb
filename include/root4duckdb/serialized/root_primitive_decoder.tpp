namespace duckdb::rootlake::serialized_codec
{

template <class T, class U> T PrimitiveDecoder::Signed(U bits)
{
    const auto maximum = static_cast<U>(std::numeric_limits<T>::max());
    return bits <= maximum ? static_cast<T>(bits) : static_cast<T>(-1 - static_cast<T>(static_cast<U>(~bits)));
}

template <SerializedPrimitiveKind KIND> auto PrimitiveDecoder::Read(const uint8_t* bytes)
{
    if constexpr (KIND == SerializedPrimitiveKind::BOOL)
    {
        return static_cast<uint8_t>(bytes[0] != 0);
    }
    else if constexpr (KIND == SerializedPrimitiveKind::INT8)
    {
        return Signed<int8_t>(bytes[0]);
    }
    else if constexpr (KIND == SerializedPrimitiveKind::UINT8)
    {
        return bytes[0];
    }
    else if constexpr (KIND == SerializedPrimitiveKind::INT16)
    {
        return Signed<int16_t>(ReadBigEndian<uint16_t>(bytes));
    }
    else if constexpr (KIND == SerializedPrimitiveKind::UINT16)
    {
        return ReadBigEndian<uint16_t>(bytes);
    }
    else if constexpr (KIND == SerializedPrimitiveKind::INT32)
    {
        return Signed<int32_t>(ReadBigEndian<uint32_t>(bytes));
    }
    else if constexpr (KIND == SerializedPrimitiveKind::UINT32)
    {
        return ReadBigEndian<uint32_t>(bytes);
    }
    else if constexpr (KIND == SerializedPrimitiveKind::INT64)
    {
        return Signed<int64_t>(ReadBigEndian<uint64_t>(bytes));
    }
    else if constexpr (KIND == SerializedPrimitiveKind::UINT64)
    {
        return ReadBigEndian<uint64_t>(bytes);
    }
    else if constexpr (KIND == SerializedPrimitiveKind::FLOAT32)
    {
        static_assert(sizeof(float) == sizeof(uint32_t));
        const auto bits = ReadBigEndian<uint32_t>(bytes);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    else if constexpr (KIND == SerializedPrimitiveKind::FLOAT64)
    {
        static_assert(sizeof(double) == sizeof(uint64_t));
        const auto bits = ReadBigEndian<uint64_t>(bytes);
        double value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
}

template <class F> bool PrimitiveDecoder::Dispatch(SerializedPrimitiveKind kind, F&& f)
{
    switch (kind)
    {
    case SerializedPrimitiveKind::BOOL:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::BOOL>{});
    case SerializedPrimitiveKind::INT8:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::INT8>{});
    case SerializedPrimitiveKind::UINT8:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::UINT8>{});
    case SerializedPrimitiveKind::INT16:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::INT16>{});
    case SerializedPrimitiveKind::UINT16:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::UINT16>{});
    case SerializedPrimitiveKind::INT32:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::INT32>{});
    case SerializedPrimitiveKind::UINT32:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::UINT32>{});
    case SerializedPrimitiveKind::INT64:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::INT64>{});
    case SerializedPrimitiveKind::UINT64:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::UINT64>{});
    case SerializedPrimitiveKind::FLOAT32:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::FLOAT32>{});
    case SerializedPrimitiveKind::FLOAT64:
        return f(std::integral_constant<SerializedPrimitiveKind, SerializedPrimitiveKind::FLOAT64>{});
    case SerializedPrimitiveKind::UNKNOWN:
        return false;
    }
    return false;
}

template <class Value>
bool PrimitiveDecoder::DecodeOne(const uint8_t* bytes, SerializedPrimitiveKind kind, Value& value)
{
    static_assert(std::is_same_v<Value, RootPrimitiveValue> || std::is_same_v<Value, double>);
    return Dispatch(kind, [&](auto tag)
    {
        const auto decoded = Read<decltype(tag)::value>(bytes);
        if constexpr (std::is_same_v<Value, RootPrimitiveValue>)
        {
            value = MakeRootPrimitive(decoded);
        }
        else
        {
            value = static_cast<Value>(decoded);
        }
        return true;
    });
}

// The caller owns frame bounds, selection, index shape and output limits.
template <class Output, class Group>
bool PrimitiveDecoder::DecodeRange(SerializedPrimitiveKind kind, Output& values, Group&& group)
{
    static_assert(std::is_same_v<Output, RootNumericBuffer> || std::is_same_v<Output, std::vector<double>>);
    return Dispatch(kind, [&](auto tag)
    {
        constexpr auto KIND = decltype(tag)::value;
        if constexpr (std::is_same_v<Output, RootNumericBuffer>)
        {
            using T = decltype(Read<KIND>(nullptr));
            auto& output = values.template Bind<T>();
            return group(output, [](const uint8_t* bytes) { return Read<KIND>(bytes); });
        }
        else
        {
            using T = typename Output::value_type;
            return group(values, [](const uint8_t* bytes) { return static_cast<T>(Read<KIND>(bytes)); });
        }
    });
}

template <class T> void ReserveGeometric(std::vector<T>& values, size_t required)
{
    if (required > values.capacity())
    {
        const auto capacity = values.capacity();
        const auto growth = capacity + std::min(capacity, values.max_size() - capacity);
        values.reserve(std::max(required, growth));
    }
}

} // namespace duckdb::rootlake::serialized_codec
