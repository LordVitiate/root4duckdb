#ifndef ROOT4DUCKDB_CORE_ROOT_MISSING_DICTIONARY_SCOPE_HPP
#define ROOT4DUCKDB_CORE_ROOT_MISSING_DICTIONARY_SCOPE_HPP

#include <set>
#include <string>
#include <string_view>

namespace duckdb::rootlake
{

void InitializeRootDictionaryDiagnostics();

class RootMissingDictionaryScope
{
  public:
    RootMissingDictionaryScope() noexcept;
    ~RootMissingDictionaryScope() noexcept;
    RootMissingDictionaryScope(const RootMissingDictionaryScope&) = delete;
    RootMissingDictionaryScope& operator=(const RootMissingDictionaryScope&) = delete;
    void Record(std::string_view name);

  private:
    RootMissingDictionaryScope* previous = nullptr;
    std::set<std::string> classes;
};

} // namespace duckdb::rootlake

#endif
