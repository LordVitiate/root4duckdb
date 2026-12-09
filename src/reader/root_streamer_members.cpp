#include "root4duckdb/reader/root_streamer_members.hpp"
#include "root4duckdb/core/root_headers.hpp"

#include <set>

namespace duckdb::rootlake
{
namespace
{

template <class Visitor>
bool VisitStreamerMembers(TClass* klass, bool discover, std::set<std::string>& active,
                          std::vector<StreamerMemberStep>& path, Visitor& visitor)
{
    if (!klass)
    {
        return false;
    }
    const std::string name = klass->GetName();
    if ((discover && name == "TObject") || !active.insert(name).second)
    {
        return false;
    }
    auto* streamer = klass->GetStreamerInfo();
    if (!streamer)
    {
        active.erase(name);
        return false;
    }
    auto* elements = streamer->GetElements();
    if (!elements)
    {
        active.erase(name);
        return false;
    }
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int i = 0; i < elements->GetEntries(); ++i)
        {
            auto* element = dynamic_cast<TStreamerElement*>(elements->At(i));
            if (!element || element->IsBase() != (pass == 1))
            {
                continue;
            }
            path.push_back({streamer, i});
            bool stop = false;
            if (pass == 0)
            {
                stop = visitor(*element, path);
            }
            else
            {
                auto* base = element->GetClassPointer();
                if (!base)
                {
                    base = TClass::GetClass(element->GetTypeName());
                }
                stop = VisitStreamerMembers(base, discover, active, path, visitor);
            }
            path.pop_back();
            if (stop)
            {
                active.erase(name);
                return true;
            }
        }
    }
    active.erase(name);
    return false;
}

} // namespace

int StreamerMemberMatch::RootIndex() const
{
    return path.empty() ? -1 : path.front().index;
}

int64_t StreamerMemberMatch::MemoryOffset() const
{
    int64_t offset = 0;
    for (auto it = path.rbegin(); it != path.rend(); ++it)
    {
        offset += it->streamer->GetElementOffset(it->index);
    }
    return offset;
}

std::optional<StreamerMemberMatch> FindStreamerMember(TClass* klass, const std::string& field)
{
    std::set<std::string> active;
    std::vector<StreamerMemberStep> path;
    std::optional<StreamerMemberMatch> result;
    auto visitor = [&](TStreamerElement& element, const std::vector<StreamerMemberStep>& steps)
    {
        if (field != element.GetName())
        {
            return false;
        }
        result = StreamerMemberMatch{&element, steps};
        return true;
    };
    VisitStreamerMembers(klass, false, active, path, visitor);
    return result;
}

std::vector<std::string> CollectStreamerMemberNames(TClass* klass)
{
    std::set<std::string> active, seen;
    std::vector<StreamerMemberStep> path;
    std::vector<std::string> names;
    auto visitor = [&](TStreamerElement& element, const std::vector<StreamerMemberStep>&)
    {
        if (seen.insert(element.GetName()).second)
        {
            names.emplace_back(element.GetName());
        }
        return false;
    };
    VisitStreamerMembers(klass, true, active, path, visitor);
    return names;
}

bool FindDirectStreamerMember(TObjArray* elements, const std::string& field, TStreamerElement*& target, int& index)
{
    target = nullptr;
    index = -1;
    for (int i = 0; elements && i < elements->GetEntries(); ++i)
    {
        auto* element = dynamic_cast<TStreamerElement*>(elements->At(i));
        if (!element)
        {
            return false;
        }
        if (!element->IsBase() && field == element->GetName())
        {
            target = element;
            index = i;
            break;
        }
    }
    return true;
}

} // namespace duckdb::rootlake
