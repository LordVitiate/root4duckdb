#include "root4duckdb/index/root_index_global_state.hpp"

#include <algorithm>
#include <cstdio>
#include <chrono>
#include <unistd.h>

namespace duckdb::rootlake
{
namespace
{

const char* IndexBuildPhaseName(IndexBuildPhase phase) noexcept
{
    switch (phase)
    {
    case IndexBuildPhase::PREPARING:
        return "preparing";
    case IndexBuildPhase::INSPECTING:
        return "inspecting";
    case IndexBuildPhase::RESTORING:
        return "restoring";
    case IndexBuildPhase::INDEXING:
        return "indexing";
    case IndexBuildPhase::COMPACTING:
        return "compacting";
    case IndexBuildPhase::PUBLISHING:
        return "publishing";
    case IndexBuildPhase::COMPLETED:
        return "completed";
    }
    return "unknown";
}

} // namespace

idx_t BuildIndexGlobalState::MaxThreads() const
{
    return 1;
}

void BuildIndexGlobalState::SetPhase(IndexBuildPhase next, idx_t total)
{
    phase_current.store(0, std::memory_order_relaxed);
    phase_total.store(total, std::memory_order_relaxed);
    phase.store(next, std::memory_order_release);
    ReportProgress(true);
}

void BuildIndexGlobalState::SetPhaseProgress(idx_t current)
{
    const auto total = phase_total.load(std::memory_order_relaxed);
    phase_current.store(total ? std::min(current, total) : current, std::memory_order_relaxed);
    ReportProgress();
}

void BuildIndexGlobalState::ReportProgress(bool phase_changed)
{
    const bool terminal = isatty(STDERR_FILENO) && isatty(STDOUT_FILENO);
    if (!log_progress && (!phase_changed || terminal))
    {
        return;
    }
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    if (phase_changed)
    {
        progress_report_after_ms.store(now + 5000, std::memory_order_relaxed);
    }
    else
    {
        auto next = progress_report_after_ms.load(std::memory_order_relaxed);
        if (now < next || !progress_report_after_ms.compare_exchange_strong(next, now + 5000))
        {
            return;
        }
    }
    const auto current_phase = phase.load(std::memory_order_acquire);
    auto current = phase_current.load(std::memory_order_relaxed);
    auto total = phase_total.load(std::memory_order_relaxed);
    if (current_phase == IndexBuildPhase::INSPECTING)
    {
        current = inspected_files.load(std::memory_order_relaxed);
        total = total_files.load(std::memory_order_relaxed);
    }
    else if (current_phase == IndexBuildPhase::INDEXING)
    {
        current = indexed_files.load(std::memory_order_relaxed);
        total = total_files.load(std::memory_order_relaxed);
    }
    else if (current_phase == IndexBuildPhase::COMPLETED)
    {
        current = total;
    }
    std::fprintf(stderr, "[ROOT4DUCKDB][INDEX] phase=%s completed=%llu/%llu\n",
                 IndexBuildPhaseName(current_phase), static_cast<unsigned long long>(current),
                 static_cast<unsigned long long>(total));
}

double BuildIndexGlobalState::Progress() const
{
    const auto ratio = [](idx_t current, idx_t total)
    {
        if (!total)
        {
            return 0.0;
        }
        return static_cast<double>(std::min(current, total)) / static_cast<double>(total);
    };
    const auto current_phase = phase.load(std::memory_order_acquire);
    const auto total = total_files.load(std::memory_order_relaxed);
    switch (current_phase)
    {
    case IndexBuildPhase::PREPARING:
        return 0.0;
    case IndexBuildPhase::INSPECTING:
        return 10.0 * ratio(inspected_files.load(std::memory_order_relaxed), total);
    case IndexBuildPhase::RESTORING:
        return 10.0 + 5.0 * ratio(phase_current.load(std::memory_order_relaxed),
                                  phase_total.load(std::memory_order_relaxed));
    case IndexBuildPhase::INDEXING:
        return 15.0 + 75.0 * ratio(indexed_files.load(std::memory_order_relaxed), total);
    case IndexBuildPhase::COMPACTING:
        return 90.0 + 5.0 * ratio(phase_current.load(std::memory_order_relaxed),
                                  phase_total.load(std::memory_order_relaxed));
    case IndexBuildPhase::PUBLISHING:
        return 95.0 + 4.0 * ratio(phase_current.load(std::memory_order_relaxed),
                                  phase_total.load(std::memory_order_relaxed));
    case IndexBuildPhase::COMPLETED:
        return 100.0;
    }
    return 0.0;
}

} // namespace duckdb::rootlake
