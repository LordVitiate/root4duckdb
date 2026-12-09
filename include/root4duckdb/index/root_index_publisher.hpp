#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_PUBLISHER_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_PUBLISHER_HPP

#include "root4duckdb/index/root_index_bind_data.hpp"
#include "root4duckdb/index/root_index_global_state.hpp"

#include <filesystem>
#include <string>

namespace duckdb
{
class ClientContext;

namespace rootlake
{

class RootIndexPublisher final
{
  public:
    void Publish(ClientContext& context, const BuildIndexBindData& bind, BuildIndexGlobalState& state,
                 const std::filesystem::path& staging) const;

};

} // namespace rootlake
} // namespace duckdb

#endif
