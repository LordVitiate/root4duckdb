#include "root4duckdb/core/root_io_diagnostic.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/core/root_headers.hpp"

#include <cstdio>
#include <memory>
#include <utility>

namespace duckdb::rootlake
{

struct RootIoDiagnostic::Impl
{
    class Perf final : public TTreePerfStats
    {
      public:
        explicit Perf(TTree* tree) : TTreePerfStats("root4duckdb_io", tree) {}
        double UnzipTime() const noexcept { return fUnzipTime; }
        uint64_t UnzipBytes() const noexcept { return static_cast<uint64_t>(fUnzipInputSize); }
        int ReadCalls() const noexcept { return fReadCalls; }
    };

    Impl(const char* reader_p, TTree* tree_p, std::string path_p)
        : perf(tree_p), tree(tree_p), reader(reader_p), path(std::move(path_p))
    {
    }

    ~Impl() noexcept
    {
        try
        {
            perf.Finish();
            std::fprintf(stderr,
                         "[ROOT4DUCKDB][ROOT_IO] tid=%llu reader=%s path=%s read_calls=%d "
                         "read_bytes=%lld read_extra_bytes=%lld disk_wall_s=%.6f unzip_wall_s=%.6f "
                         "unzip_input_bytes=%llu\n",
                         static_cast<unsigned long long>(RootDiagnosticTid()), reader.c_str(), path.c_str(),
                         perf.ReadCalls(), static_cast<long long>(perf.GetBytesRead()),
                         static_cast<long long>(perf.GetBytesReadExtra()), perf.GetDiskTime(), perf.UnzipTime(),
                         static_cast<unsigned long long>(perf.UnzipBytes()));
            tree->SetPerfStats(nullptr);
        }
        catch (...)
        {
            tree->SetPerfStats(nullptr);
        }
    }

    Perf perf;
    TTree* tree;
    std::string reader;
    std::string path;
};

RootIoDiagnostic::RootIoDiagnostic(const char* reader, TTree* tree, std::string path)
    : impl(tree ? std::make_unique<Impl>(reader, tree, std::move(path)) : nullptr)
{
}

RootIoDiagnostic::~RootIoDiagnostic() noexcept = default;

} // namespace duckdb::rootlake
