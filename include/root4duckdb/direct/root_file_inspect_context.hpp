#ifndef ROOT4DUCKDB_DIRECT_ROOT_FILE_INSPECT_CONTEXT_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_FILE_INSPECT_CONTEXT_HPP

#include "root4duckdb/reader/root_path.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>

class TFile;
class TObject;
class TTree;

namespace duckdb::rootlake::direct
{

struct RootScanBindData;

class RootFileInspectContext final
{
  public:
    RootFileInspectContext(RootScanBindData& bind_data, bool has_requested_path, std::string requested_path,
                           bool dictionary_loaded);
    ~RootFileInspectContext() noexcept;
    RootFileInspectContext(const RootFileInspectContext&) = delete;
    RootFileInspectContext& operator=(const RootFileInspectContext&) = delete;
    RootFileInspectContext(RootFileInspectContext&&) = delete;
    RootFileInspectContext& operator=(RootFileInspectContext&&) = delete;

    [[nodiscard]] TFile& File() const noexcept;
    [[nodiscard]] bool HasRequestedPath() const noexcept;
    [[nodiscard]] const std::string& RequestedPath() const noexcept;
    [[nodiscard]] const RootPath& Path() const noexcept;
    [[nodiscard]] bool DictionaryLoaded() const noexcept;
    std::optional<std::reference_wrapper<TObject>> ExactObject();
    std::optional<std::reference_wrapper<TObject>> RootObject();
    std::optional<std::reference_wrapper<TTree>> DefaultTree();

  private:
    std::unique_ptr<TFile> file_;
    std::string requested_path_;
    RootPath path_;
    std::optional<std::reference_wrapper<TObject>> exact_object_;
    std::optional<std::reference_wrapper<TObject>> root_object_;
    std::optional<std::reference_wrapper<TTree>> default_tree_;
    bool has_requested_path_ = false;
    bool dictionary_loaded_ = false;
    bool exact_object_resolved_ = false;
    bool root_object_resolved_ = false;
    bool default_tree_resolved_ = false;
};

} // namespace duckdb::rootlake::direct

#endif
