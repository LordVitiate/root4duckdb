#include "root4duckdb/core/root_file_metadata.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>

using namespace duckdb::rootlake;
namespace fs = std::filesystem;

int main()
{
    char pattern[] = "/tmp/root4duckdb-source-identity.XXXXXX";
    const auto* directory = mkdtemp(pattern);
    if (!directory) throw std::runtime_error("mkdtemp failed");
    const fs::path root(directory);
    const auto file = root / "source.root";
    const auto replacement = root / "replacement.root";
    const auto write = [](const fs::path& path, const char* content)
    {
        std::ofstream output(path, std::ios::binary);
        output << content;
        output.close();
        if (!output) throw std::runtime_error("write failed");
    };
    write(file, "abcd");
    const auto initial = ReadRootSourceIdentity(file.string());
    assert(initial.available && initial.size == 4);
    assert(ReadRootSourceIdentity(file.string()) == initial);
    assert(!(initial != initial));
    const auto verify_change = [&](const RootSourceIdentity& other)
    {
        assert(initial != other && other != initial);
        assert(!(initial == other) && !(other == initial));
    };
    auto different = initial;
    different.available = false;
    verify_change(different);
    different = initial;
    ++different.size;
    verify_change(different);
    different = initial;
    ++different.mtime_ns;
    verify_change(different);
    different = initial;
    ++different.device;
    verify_change(different);
    different = initial;
    ++different.inode;
    verify_change(different);
    different = initial;
    ++different.ctime_ns;
    verify_change(different);
    const auto timestamp = fs::last_write_time(file);
    write(replacement, "wxyz");
    fs::last_write_time(replacement, timestamp);
    fs::rename(replacement, file);
    const auto changed = ReadRootSourceIdentity(file.string());
    assert(changed.available && changed.size == initial.size && changed.mtime_ns == initial.mtime_ns);
    assert(changed != initial && changed.inode != initial.inode);
    fs::remove(file);
    assert(!ReadRootSourceIdentity(file.string()).available);
    assert(!ReadRootSourceIdentity("root://example.invalid/file.root").available);
    assert(!ReadRootSourceIdentity(root.string()).available);
    fs::remove(root);
}
