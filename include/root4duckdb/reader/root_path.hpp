#ifndef ROOT4DUCKDB_READER_ROOT_PATH_HPP
#define ROOT4DUCKDB_READER_ROOT_PATH_HPP

#include <string>
#include <string_view>
#include <vector>

namespace duckdb::rootlake
{

class RootPath final
{
  public:
    explicit RootPath(std::string raw_path);
    [[nodiscard]] bool Empty() const noexcept;
    [[nodiscard]] const std::string& Canonical() const noexcept;
    [[nodiscard]] std::string ObjectKey() const;
    [[nodiscard]] std::string_view RootClass() const noexcept;
    [[nodiscard]] const std::vector<std::string>& Components() const noexcept;
    [[nodiscard]] std::vector<std::string> Fields() const;

  private:
    std::string canonical_;
    std::vector<std::string> components_;
};

} // namespace duckdb::rootlake

#endif
