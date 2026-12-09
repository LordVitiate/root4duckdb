#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_EXECUTION_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_EXECUTION_HPP

#include "root4duckdb/dataset/root_dataset_scan_types.hpp"

namespace duckdb
{
class ClientContext;

namespace rootlake
{
class RootEntryReader;
struct DatasetBindData;
struct DatasetGlobalState;
struct DatasetLocalState;

namespace dataset_execution
{

double ScanProgress(const DatasetGlobalState& global);
void ReportProgress(DatasetGlobalState& global);
void FlushReadCounters(DatasetLocalState& local, DatasetGlobalState& global);
void OpenTaskFile(const DatasetBindData& bind, DatasetGlobalState& global, DatasetLocalState& local,
                  const RootBasketTask& task);
bool ClaimTask(const DatasetBindData& bind, DatasetGlobalState& global, DatasetLocalState& local);
bool PassesPathPredicates(const DatasetBindData& bind, DatasetLocalState& local,
                          RootEntryReader& object_entry, uint64_t entry);
void PrepareStructuralSelection(ClientContext& context, const DatasetBindData& bind,
                                const DatasetGlobalState& global, DatasetLocalState& local);
bool LoadNextEntry(ClientContext& context, const DatasetBindData& bind, DatasetLocalState& local,
                   DatasetGlobalState& global);

} // namespace dataset_execution
} // namespace rootlake
} // namespace duckdb

#endif
