#include "root4duckdb/reader/root_compressed_sections.hpp"

#include "root4duckdb/core/root_headers.hpp"

#include <limits>

namespace duckdb::rootlake
{

namespace
{

bool DecodeLegacyRootBlock(uint8_t* input, size_t input_size, uint8_t* output, size_t output_size,
                           std::string& failure_reason)
{
    if (input_size > static_cast<size_t>(std::numeric_limits<int>::max()) ||
        output_size > static_cast<size_t>(std::numeric_limits<int>::max()))
    {
        failure_reason = "ROOT codec block exceeds unzip integer range";
        return false;
    }
    int source_size = static_cast<int>(input_size);
    int target_size = static_cast<int>(output_size);
    int written = 0;
    R__unzip(&source_size, input, &target_size, output, &written);
    if (written != target_size)
    {
        failure_reason = "ROOT codec section decompression failed";
        return false;
    }
    return true;
}

bool ReadFileRange(TFile* file, uint64_t offset, uint64_t size, uint8_t* output, std::string& failure_reason)
{
    if (!file || !output || offset > static_cast<uint64_t>(std::numeric_limits<Long64_t>::max()) ||
        size > static_cast<uint64_t>(std::numeric_limits<Int_t>::max()))
    {
        failure_reason = "ROOT compressed section exceeds supported file-read range";
        return false;
    }
    Int_t status = 0;
    {
        R__LOCKGUARD_IMT(gROOTMutex);
        status =
            file->ReadBuffer(reinterpret_cast<char*>(output), static_cast<Long64_t>(offset), static_cast<Int_t>(size));
    }
    if (status)
    {
        failure_reason = "ROOT compressed section file read failed";
        return false;
    }
    return true;
}

} // namespace

bool ReadRootPhysicalBytes(TFile* file, uint64_t offset, uint64_t size, uint8_t* output, std::string& reason)
{
    return ReadFileRange(file, offset, size, output, reason);
}

bool DecodeRootOtherCodec(uint8_t* input, size_t input_size, uint8_t* output, size_t output_size,
                          std::string& reason)
{
    return DecodeLegacyRootBlock(input, input_size, output, output_size, reason);
}

} // namespace duckdb::rootlake
