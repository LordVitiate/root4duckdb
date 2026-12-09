#include "root4duckdb/direct/root_file_inspect_context.hpp"
#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_file_opener.hpp"
#include "root4duckdb/core/root_text.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"

#include "duckdb/common/exception.hpp"

#include <utility>

namespace duckdb::rootlake::direct
{

RootFileInspectContext::RootFileInspectContext(RootScanBindData& bind_data, bool has_requested_path,
                                               std::string requested_path, bool dictionary_loaded)
    : requested_path_(std::move(requested_path)), path_(requested_path_), has_requested_path_(has_requested_path),
      dictionary_loaded_(dictionary_loaded)
{
    if (bind_data.root_paths.empty())
    {
        throw InternalException("ROOT input resolver returned no files");
    }
    const auto& source = bind_data.root_paths.front();
    RootDebug("FILE.BEFORE_OPEN", "mode=inspect source_id=0 path=" + source);
    auto opened = rootlake::OpenRootFile(source);
    bind_data.bind_open_us += opened.elapsed_us;
    RootDebug("FILE.AFTER_OPEN", "mode=inspect source_id=0 attempts=" + std::to_string(opened.attempts) +
                                     " elapsed_us=" + std::to_string(opened.elapsed_us) +
                                     " zombie=" + std::to_string(opened.file && opened.file->IsZombie() ? 1 : 0));
    if (!opened)
    {
        throw IOException(rootlake::RootOpenFailureMessage(
            "Failed to open a required ROOT input while creating bind inspection context",
            {source + ": " + opened.error}));
    }
    file_ = std::move(opened.file);
    bind_data.representative_source_id = 0;
    bind_data.root_path = source;
}

RootFileInspectContext::~RootFileInspectContext() noexcept = default;

TFile& RootFileInspectContext::File() const noexcept
{
    return *file_;
}

bool RootFileInspectContext::HasRequestedPath() const noexcept
{
    return has_requested_path_;
}

const std::string& RootFileInspectContext::RequestedPath() const noexcept
{
    return requested_path_;
}

const RootPath& RootFileInspectContext::Path() const noexcept
{
    return path_;
}

bool RootFileInspectContext::DictionaryLoaded() const noexcept
{
    return dictionary_loaded_;
}

std::optional<std::reference_wrapper<TObject>> RootFileInspectContext::ExactObject()
{
    if (!exact_object_resolved_)
    {
        if (auto* object = File().Get(Path().ObjectKey().c_str()))
        {
            exact_object_ = std::ref(*object);
        }
        exact_object_resolved_ = true;
    }
    return exact_object_;
}

std::optional<std::reference_wrapper<TObject>> RootFileInspectContext::RootObject()
{
    if (!root_object_resolved_)
    {
        const std::string key(Path().RootClass());
        if (!key.empty())
        {
            if (auto* object = File().Get(key.c_str()))
            {
                root_object_ = std::ref(*object);
            }
        }
        root_object_resolved_ = true;
    }
    return root_object_;
}

std::optional<std::reference_wrapper<TTree>> RootFileInspectContext::DefaultTree()
{
    if (!default_tree_resolved_)
    {
        if (auto* tree = rootlake::FindTree(File(), "", ""))
        {
            default_tree_ = std::ref(*tree);
        }
        default_tree_resolved_ = true;
    }
    return default_tree_;
}

} // namespace duckdb::rootlake::direct
