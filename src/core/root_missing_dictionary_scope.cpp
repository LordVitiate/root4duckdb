#include "root4duckdb/core/root_missing_dictionary_scope.hpp"

#include "root4duckdb/core/root_headers.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace duckdb::rootlake
{
namespace
{

thread_local RootMissingDictionaryScope* active_scope = nullptr;

void DictionaryErrorHandler(int level, Bool_t abort_requested, const char* location, const char* message)
{
    constexpr std::string_view prefix = "no dictionary for class ";
    constexpr std::string_view suffix = " is available";
    if (active_scope && level == kWarning && !abort_requested && location && message &&
        std::strcmp(location, "TClass::Init") == 0 && gErrorIgnoreLevel <= kWarning)
    {
        const std::string_view text(message);
        if (text.size() > prefix.size() + suffix.size() && text.substr(0, prefix.size()) == prefix &&
            text.substr(text.size() - suffix.size()) == suffix)
        {
            try
            {
                active_scope->Record(text.substr(prefix.size(), text.size() - prefix.size() - suffix.size()));
                return;
            }
            catch (...)
            {
                // Diagnostics must not prevent forwarding a ROOT warning.
            }
        }
    }
    DefaultErrorHandler(level, abort_requested, location, message);
}

} // namespace

void InitializeRootDictionaryDiagnostics()
{
    static std::once_flag initialized;
    std::call_once(initialized, []
    {
        const auto* mode = std::getenv("ROOT4DUCKDB_ROOT_DIAGNOSTICS");
        if (mode && std::strcmp(mode, "raw") == 0)
        {
            return;
        }
        // Initialize ROOT before inspecting its default handler. Leave host custom handlers alone.
        static_cast<void>(gROOT->GetVersion());
        if (GetErrorHandler() == DefaultErrorHandler)
        {
            SetErrorHandler(DictionaryErrorHandler);
        }
    });
}

RootMissingDictionaryScope::RootMissingDictionaryScope() noexcept : previous(active_scope)
{
    if (!previous)
    {
        active_scope = this;
    }
}

RootMissingDictionaryScope::~RootMissingDictionaryScope() noexcept
{
    if (previous)
    {
        return;
    }
    active_scope = nullptr;
    if (classes.empty())
    {
        return;
    }
    flockfile(stderr);
    std::fprintf(stderr, "[ROOT4DUCKDB][DICT] Missing dictionaries: %zu classes\n", classes.size());
    for (const auto& name : classes)
    {
        std::fprintf(stderr, "  %s\n", name.c_str());
    }
    funlockfile(stderr);
}

void RootMissingDictionaryScope::Record(std::string_view name)
{
    classes.emplace(name);
}

} // namespace duckdb::rootlake
