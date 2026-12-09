#include "root4duckdb/direct/root_direct_scheduler.hpp"

#include <string>
#include <vector>

int main()
{
    using duckdb::rootlake::RootDirectFileScheduler;
    using duckdb::rootlake::RootDirectFileTask;
    const std::vector<std::string> files{"a", "b", "c", "d"};
    RootDirectFileScheduler scheduler(files, 2);
    RootDirectFileTask first, second;
    if (scheduler.Progress() != 0.0 || !scheduler.Claim(first) || !scheduler.Claim(second))
    {
        return 1;
    }
    scheduler.RecordOpen(first, 1, 0);
    scheduler.RecordOpen(second, 1, 0);
    if (scheduler.Progress() != 0.0)
    {
        return 2;
    }
    scheduler.RecordComplete(second, 0, 0, 0);
    if (scheduler.Progress() != 25.0)
    {
        return 3;
    }
    scheduler.RecordComplete(first, 0, 0, 0);
    if (scheduler.Progress() != 50.0 || !scheduler.Claim(first) || !scheduler.Claim(second))
    {
        return 4;
    }
    scheduler.RecordComplete(first, 0, 0, 0);
    if (scheduler.Progress() != 75.0)
    {
        return 5;
    }
    scheduler.RecordComplete(second, 0, 0, 0);
    if (scheduler.Progress() != 100.0 || !scheduler.AllFilesFinished())
    {
        return 6;
    }
    RootDirectFileScheduler pruned(files, 1);
    pruned.SetSourceRange(1, 1);
    if (!pruned.Claim(first) || first.source_id != 1 || pruned.Progress() != 25.0)
    {
        return 7;
    }
    pruned.RecordComplete(first, 0, 0, 0);
    if (pruned.Progress() != 50.0 || pruned.Claim(first) || pruned.Progress() != 100.0)
    {
        return 8;
    }
    RootDirectFileScheduler failed(files, 1);
    if (!failed.Claim(first) || !failed.Claim(second))
    {
        return 9;
    }
    failed.RecordFailure(first, "test");
    failed.RecordUnavailable(second, 1, 0);
    if (failed.Progress() != 0.0)
    {
        return 10;
    }
    RootDirectFileScheduler empty({}, 1);
    return empty.Progress() == 100.0 ? 0 : 11;
}
