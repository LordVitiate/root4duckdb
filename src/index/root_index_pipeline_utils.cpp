#include "root4duckdb/index/root_index_pipeline_utils.hpp"

#include "root4duckdb/core/root_file_metadata.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

namespace duckdb::rootlake
{

namespace fs = std::filesystem;

std::string TimestampId()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    return std::to_string(ns);
}

std::vector<std::string> ParseLogicalPaths(const std::string& raw)
{
    std::vector<std::string> paths;
    const auto first = raw.find_first_not_of(" \t\r\n");
    if (first != std::string::npos && raw[first] == '[')
    {
        auto json = nlohmann::json::parse(raw);
        if (!json.is_array())
        {
            throw InvalidInputException("logical paths JSON must be an array");
        }
        for (const auto& item : json)
        {
            if (!item.is_string())
            {
                throw InvalidInputException("logical paths JSON entries must be strings");
            }
            paths.push_back(NormalizePath(item.get<std::string>()));
        }
    }
    else
    {
        std::stringstream ss(raw);
        std::string path;
        while (std::getline(ss, path, ','))
        {
            const auto begin = path.find_first_not_of(" \t\r\n");
            if (begin == std::string::npos)
            {
                continue;
            }
            const auto end = path.find_last_not_of(" \t\r\n");
            paths.push_back(NormalizePath(path.substr(begin, end - begin + 1)));
        }
    }
    std::sort(paths.begin(), paths.end());
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    if (paths.empty())
    {
        throw InvalidInputException("At least one logical ROOT path is required");
    }
    const auto root_class = ParsePath(paths.front()).root_class;
    for (const auto& path : paths)
    {
        if (ParsePath(path).root_class != root_class)
        {
            throw InvalidInputException(
                "One root_build_index call can index multiple paths only from one top-level ROOT class");
        }
    }
    return paths;
}

std::string LogicalPathsJSON(const std::vector<std::string>& paths)
{
    const nlohmann::json json = paths;
    return json.dump();
}

std::string FileContentFingerprint(const std::string& path)
{
    if (path.empty())
    {
        return {};
    }
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        throw IOException("Cannot open file for content fingerprint: " + path);
    }
    uint64_t hash = 14695981039346656037ULL;
    std::array<char, 1024 * 1024> buffer{};
    while (input)
    {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0)
        {
            hash = FNV1a64(buffer.data(), static_cast<size_t>(count), hash);
        }
    }
    if (input.bad() || !input.eof())
    {
        throw IOException("Cannot read complete file for content fingerprint: " + path);
    }
    return Hex64(hash);
}

std::string ManifestFingerprint(const std::vector<std::string>& files)
{
    uint64_t hash = FNV1a64(std::to_string(ROOT_LAKE_INDEX_VERSION));
    for (const auto& file : files)
    {
        const auto identity = ReadRootSourceIdentity(file);
        const auto size = identity.size;
        const auto mtime = identity.mtime_ns;
        hash = FNV1a64(file, hash);
        hash = FNV1a64(&size, sizeof(size), hash);
        hash = FNV1a64(&mtime, sizeof(mtime), hash);
    }
    return Hex64(hash);
}

std::string SourceInventoryFingerprint(const std::vector<std::string>& files)
{
    uint64_t hash = FNV1a64("root4duckdb-source-inventory-v1");
    for (const auto& file : files)
    {
        const auto identity = ReadRootSourceIdentity(file);
        const auto length = static_cast<uint64_t>(file.size());
        hash = FNV1a64(&length, sizeof(length), hash);
        hash = FNV1a64(file, hash);
        const uint8_t available = identity.available ? 1 : 0;
        hash = FNV1a64(&available, sizeof(available), hash);
        hash = FNV1a64(&identity.size, sizeof(identity.size), hash);
        hash = FNV1a64(&identity.mtime_ns, sizeof(identity.mtime_ns), hash);
        hash = FNV1a64(&identity.device, sizeof(identity.device), hash);
        hash = FNV1a64(&identity.inode, sizeof(identity.inode), hash);
        hash = FNV1a64(&identity.ctime_ns, sizeof(identity.ctime_ns), hash);
    }
    return Hex64(hash);
}

void WriteFailureReport(const fs::path& output_dir, const std::string& snapshot_id,
                        const std::vector<RootIndexBuildStatus>& statuses)
{
    fs::create_directories(output_dir);
    const auto report = output_dir / ("failed-" + snapshot_id + ".csv");
    std::ofstream out(report, std::ios::binary);
    out << "file_path,status,message\n";
    for (const auto& status : statuses)
    {
        if (status.status == "OK")
        {
            continue;
        }
        out << CsvEscape(status.file_path) << ',' << CsvEscape(status.status) << ',' << CsvEscape(status.message)
            << '\n';
    }
}

bool IsSafePublishTableName(const std::string& name)
{
    if (name.empty())
    {
        return false;
    }
    for (const char c : name)
    {
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'))
        {
            return false;
        }
    }
    return true;
}

} // namespace duckdb::rootlake
