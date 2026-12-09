#ifndef ROOT4DUCKDB_CORE_ROOT_FILE_OPENER_HPP
#define ROOT4DUCKDB_CORE_ROOT_FILE_OPENER_HPP

#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/core/root_file_open_result.hpp"
#include "root4duckdb/core/root_file_unavailable_exception.hpp"

#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

class TTree;

namespace duckdb::rootlake
{

/// Opens a file with a deliberately small transient retry budget.
RootFileOpenResult OpenRootFile(const std::string& path, uint32_t max_attempts = 2);

/// Owns one opened file and its selected tree.
class RootFileHandle
{
  public:
    /// Replaces the current file and resolves the requested tree.
    RootFileOpenResult Open(const std::string& file_path, const std::string& tree_name,
                            std::mutex* sync_mutex = nullptr);
    /// Releases the current file and tree.
    void Close();

    TFile* GetTFile() const;
    TTree* GetTTree() const;
    bool IsValid() const;

  private:
    std::unique_ptr<TFile> file_;
    TTree* tree_ = nullptr;
    std::string tree_name_;
};

} // namespace duckdb::rootlake

#endif
