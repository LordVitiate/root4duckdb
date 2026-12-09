#include "root4duckdb/reader/root_path.hpp"

namespace duckdb::rootlake
{

RootPath::RootPath(std::string raw_path)
{
    size_t position = 0;
    while (position < raw_path.size())
    {
        while (position < raw_path.size() && raw_path[position] == '/')
        {
            ++position;
        }
        const size_t begin = position;
        while (position < raw_path.size() && raw_path[position] != '/')
        {
            ++position;
        }
        if (position > begin)
        {
            components_.emplace_back(raw_path.substr(begin, position - begin));
        }
    }
    if (components_.empty())
    {
        if (raw_path.find('/') != std::string::npos)
        {
            canonical_ = "/";
        }
        return;
    }
    for (const auto& component : components_)
    {
        canonical_ += "/";
        canonical_ += component;
    }
}

bool RootPath::Empty() const noexcept
{
    return components_.empty();
}

const std::string& RootPath::Canonical() const noexcept
{
    return canonical_;
}

std::string RootPath::ObjectKey() const
{
    return canonical_.size() > 1 ? canonical_.substr(1) : std::string();
}

std::string_view RootPath::RootClass() const noexcept
{
    return components_.empty() ? std::string_view() : std::string_view(components_.front());
}

const std::vector<std::string>& RootPath::Components() const noexcept
{
    return components_;
}

std::vector<std::string> RootPath::Fields() const
{
    return components_.size() > 1 ? std::vector<std::string>(components_.begin() + 1, components_.end())
                                  : std::vector<std::string>();
}

} // namespace duckdb::rootlake
