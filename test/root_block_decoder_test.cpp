#include "root4duckdb/reader/root_block_decoder.hpp"

#include <cassert>
#include <algorithm>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>
#include <zlib.h>

using duckdb::rootlake::DecodeRootBlock;
using duckdb::rootlake::ROOT_ZIP_HEADER_SIZE;

int legacy_calls = 0;

bool OtherCodec(uint8_t* input, size_t input_size, uint8_t* output, size_t output_size, std::string&)
{
    ++legacy_calls;
    if (input_size != output_size + ROOT_ZIP_HEADER_SIZE)
    {
        return false;
    }
    for (size_t i = 0; i < output_size; ++i)
    {
        output[i] = input[i + ROOT_ZIP_HEADER_SIZE];
    }
    return true;
}

int main()
{
    static_assert(ROOT_ZIP_HEADER_SIZE == 9);
    std::vector<uint8_t> raw(200000);
    for (size_t i = 0; i < raw.size(); ++i)
    {
        raw[i] = static_cast<uint8_t>((i * 37) % 251);
    }
    uLongf zipped_size = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> zipped(ROOT_ZIP_HEADER_SIZE + static_cast<size_t>(zipped_size));
    const int zipped_status = compress2(zipped.data() + ROOT_ZIP_HEADER_SIZE, &zipped_size, raw.data(),
                                        static_cast<uLong>(raw.size()), 6);
    assert(zipped_status == Z_OK);
    zipped.resize(ROOT_ZIP_HEADER_SIZE + static_cast<size_t>(zipped_size));
    zipped[0] = 'Z';
    zipped[1] = 'L';
    zipped[2] = 8;
    for (size_t i = 0; i < 3; ++i)
    {
        zipped[3 + i] = static_cast<uint8_t>(zipped_size >> (8 * i));
        zipped[6 + i] = static_cast<uint8_t>(raw.size() >> (8 * i));
    }
    std::vector<uint8_t> output(raw.size());
    std::string reason;
    assert(!DecodeRootBlock(nullptr, raw.size(), output.data(), output.size(), false, nullptr, reason));
    assert(!DecodeRootBlock(raw.data(), raw.size(), nullptr, output.size(), false, nullptr, reason));
    assert(DecodeRootBlock(zipped.data(), zipped.size(), output.data(), output.size(), true, OtherCodec, reason));
    assert(output == raw);
    assert(legacy_calls == 0);
    output.assign(raw.size(), 0);
    assert(DecodeRootBlock(raw.data(), raw.size(), output.data(), output.size(), false, nullptr, reason));
    assert(output == raw);
    std::vector<uint8_t> legacy(ROOT_ZIP_HEADER_SIZE + raw.size());
    legacy[0] = 'L';
    legacy[1] = '4';
    std::copy(raw.begin(), raw.end(), legacy.begin() + ROOT_ZIP_HEADER_SIZE);
    output.assign(raw.size(), 0);
    assert(DecodeRootBlock(legacy.data(), legacy.size(), output.data(), output.size(), true, OtherCodec, reason));
    assert(output == raw);
    assert(legacy_calls == 1);
    auto repeated_decode = [&raw, &zipped]() {
        auto input = zipped;
        auto corrupted = zipped;
        corrupted[ROOT_ZIP_HEADER_SIZE] ^= 0xff;
        std::vector<uint8_t> decoded(raw.size());
        std::string error;
        for (int i = 0; i < 64; ++i)
        {
            assert(!DecodeRootBlock(corrupted.data(), corrupted.size(), decoded.data(), decoded.size(),
                                    true, nullptr, error));
            error.clear();
            assert(DecodeRootBlock(input.data(), input.size(), decoded.data(), decoded.size(),
                                   true, nullptr, error));
            assert(decoded == raw);
        }
    };
    std::thread first(repeated_decode);
    std::thread second(repeated_decode);
    repeated_decode();
    first.join();
    second.join();
    zipped[5] ^= 1;
    assert(!DecodeRootBlock(zipped.data(), zipped.size(), output.data(), output.size(), true, OtherCodec, reason));
    assert(legacy_calls == 1);
}
