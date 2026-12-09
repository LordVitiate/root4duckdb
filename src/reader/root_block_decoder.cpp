#include "root4duckdb/reader/root_block_decoder.hpp"

#include <algorithm>
#include <cstring>
#include <dlfcn.h>
#include <memory>

namespace duckdb::rootlake
{
namespace
{

struct LibdeflateApi
{
    using Alloc = void* (*)();
    using Decompress = int (*)(void*, const void*, size_t, void*, size_t, size_t*);
    using Free = void (*)(void*);

    LibdeflateApi()
    {
        handle = dlopen("libdeflate.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!handle)
        {
            return;
        }
        alloc = Resolve<Alloc>("libdeflate_alloc_decompressor");
        decompress = Resolve<Decompress>("libdeflate_zlib_decompress");
        free = Resolve<Free>("libdeflate_free_decompressor");
    }

    ~LibdeflateApi()
    {
        if (handle)
        {
            dlclose(handle);
        }
    }

    LibdeflateApi(const LibdeflateApi&) = delete;
    LibdeflateApi& operator=(const LibdeflateApi&) = delete;

    template <typename Function> Function Resolve(const char* name) const
    {
        static_assert(sizeof(Function) == sizeof(void*));
        const void* address = dlsym(handle, name);
        Function function = nullptr;
        std::memcpy(&function, &address, sizeof(function));
        return function;
    }

    bool Available() const noexcept
    {
        return alloc && decompress && free;
    }

    void* handle = nullptr;
    Alloc alloc = nullptr;
    Decompress decompress = nullptr;
    Free free = nullptr;
};

uint32_t ReadU24(const uint8_t* bytes) noexcept
{
    return static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8U) |
           (static_cast<uint32_t>(bytes[2]) << 16U);
}

class RootUncompressedBlockDecoder final : public RootBlockDecoder
{
  public:
    bool Decode(const uint8_t* input, size_t input_size, uint8_t* output, size_t output_size,
                std::string& failure_reason) const override
    {
        if (input_size != output_size)
        {
            failure_reason = "uncompressed ROOT block size mismatch";
            return false;
        }
        std::copy_n(input, input_size, output);
        return true;
    }
};

class RootLibdeflateBlockDecoder final : public RootBlockDecoder
{
  public:
    bool Decode(const uint8_t* input, size_t input_size, uint8_t* output, size_t output_size,
                std::string& failure_reason) const override
    {
        if (input_size < ROOT_ZIP_HEADER_SIZE || input[2] != 8 ||
            static_cast<size_t>(ReadU24(input + 3)) != input_size - ROOT_ZIP_HEADER_SIZE ||
            static_cast<size_t>(ReadU24(input + 6)) != output_size)
        {
            failure_reason = "invalid ROOT ZLIB block header";
            return false;
        }
        thread_local const LibdeflateApi api;
        if (!api.Available())
        {
            failure_reason = "libdeflate.so.0 is unavailable";
            return false;
        }
        thread_local std::unique_ptr<void, LibdeflateApi::Free> decoder(nullptr, api.free);
        if (!decoder)
        {
            decoder.reset(api.alloc());
        }
        if (!decoder)
        {
            failure_reason = "libdeflate decompressor allocation failed";
            return false;
        }
        size_t written = 0;
        const int status = api.decompress(decoder.get(), input + ROOT_ZIP_HEADER_SIZE,
                                          input_size - ROOT_ZIP_HEADER_SIZE, output, output_size, &written);
        if (status != 0 || written != output_size)
        {
            failure_reason = "libdeflate failed to decode ROOT ZLIB block";
            return false;
        }
        return true;
    }
};

} // namespace

bool DecodeRootBlock(uint8_t* input, size_t input_size, uint8_t* output, size_t output_size, bool compressed,
                     RootLegacyDecode legacy, std::string& failure_reason)
{
    if (!input || !output || input_size == 0 || output_size == 0)
    {
        failure_reason = "ROOT block has invalid input or output bounds";
        return false;
    }
    if (!compressed)
    {
        return RootUncompressedBlockDecoder().Decode(input, input_size, output, output_size, failure_reason);
    }
    if (input_size < ROOT_ZIP_HEADER_SIZE)
    {
        failure_reason = "truncated ROOT compression header";
        return false;
    }
    if (input[0] == 'Z' && input[1] == 'L')
    {
        return RootLibdeflateBlockDecoder().Decode(input, input_size, output, output_size, failure_reason);
    }
    if (!legacy || !legacy(input, input_size, output, output_size, failure_reason))
    {
        if (failure_reason.empty())
        {
            failure_reason = "ROOT codec decompression failed";
        }
        return false;
    }
    return true;
}

} // namespace duckdb::rootlake
