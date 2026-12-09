#ifndef ROOT4DUCKDB_READER_ROOT_STREAMER_MEMBERS_HPP
#define ROOT4DUCKDB_READER_ROOT_STREAMER_MEMBERS_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class TClass;
class TObjArray;
class TStreamerElement;
class TVirtualStreamerInfo;

namespace duckdb::rootlake
{

struct StreamerMemberStep
{
    TVirtualStreamerInfo* streamer;
    int index;
};

struct StreamerMemberMatch
{
    TStreamerElement* element = nullptr;
    std::vector<StreamerMemberStep> path;

    int RootIndex() const;
    int64_t MemoryOffset() const;
};

std::optional<StreamerMemberMatch> FindStreamerMember(TClass* klass, const std::string& field);
std::vector<std::string> CollectStreamerMemberNames(TClass* klass);
bool FindDirectStreamerMember(TObjArray* elements, const std::string& field, TStreamerElement*& target, int& index);

} // namespace duckdb::rootlake

#endif
