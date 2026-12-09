#ifndef ROOT4DUCKDB_CORE_ROOT_DEBUG_OPERATION_SCOPE_HPP
#define ROOT4DUCKDB_CORE_ROOT_DEBUG_OPERATION_SCOPE_HPP

#include <cstdint>
#include <string>

namespace duckdb
{

class RootDebugOperationScope final
{
  public:
    explicit RootDebugOperationScope(std::string label_p);
    RootDebugOperationScope(const RootDebugOperationScope&) = delete;
    RootDebugOperationScope& operator=(const RootDebugOperationScope&) = delete;
    RootDebugOperationScope(RootDebugOperationScope&&) = delete;
    RootDebugOperationScope& operator=(RootDebugOperationScope&&) = delete;
    ~RootDebugOperationScope();

    uint64_t Id() const;

  private:
    uint64_t previous_id = 0;
    std::string label;
};

} // namespace duckdb

#endif
