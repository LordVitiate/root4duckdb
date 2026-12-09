#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/core/root_debug.hpp"

namespace duckdb::rootlake::direct
{

RootScanBindData::~RootScanBindData() noexcept
{
    try
    {
        RootDebug("BIND_DATA.DTOR_BODY", "this=" + RootPointer(this) + " root_path=" + root_path +
                                             " columns=" + std::to_string(columns.size()));
    }
    catch (...)
    {
        // Diagnostics must not make destruction terminate the process.
    }
}
bool RootScanBindData::IsMultiFile() const
{
    return root_paths.size() > 1;
}

bool RootScanBindData::IsSemanticMode() const noexcept
{
    return std::holds_alternative<RootSemanticScanMode>(scan_mode);
}

bool RootScanBindData::IsBrowseMode() const noexcept
{
    return std::holds_alternative<RootBrowseScanMode>(scan_mode);
}

bool RootScanBindData::IsPrimitiveTreeMode() const noexcept
{
    return std::holds_alternative<RootPrimitiveTreeScanMode>(scan_mode);
}

bool RootScanBindData::IsHistogramMode() const noexcept
{
    return std::holds_alternative<RootHistogramScanMode>(scan_mode);
}

bool RootScanBindData::IsEmptyMode() const noexcept
{
    return std::holds_alternative<RootEmptyScanMode>(scan_mode);
}

const RootBrowseScanMode* RootScanBindData::BrowseMode() const noexcept
{
    return std::get_if<RootBrowseScanMode>(&scan_mode);
}

const RootHistogramScanMode* RootScanBindData::HistogramMode() const noexcept
{
    return std::get_if<RootHistogramScanMode>(&scan_mode);
}

void RootScanBindData::SelectSemanticMode()
{
    scan_mode.emplace<RootSemanticScanMode>();
}

void RootScanBindData::SelectBrowseMode(std::vector<std::string> children)
{
    scan_mode.emplace<RootBrowseScanMode>(RootBrowseScanMode{std::move(children)});
}

void RootScanBindData::SelectPrimitiveTreeMode()
{
    scan_mode.emplace<RootPrimitiveTreeScanMode>();
}

void RootScanBindData::SelectHistogramMode(rootlake::RootHistogramBinding binding, std::unique_ptr<TH1> object)
{
    scan_mode.emplace<RootHistogramScanMode>(RootHistogramScanMode{std::move(binding), std::move(object)});
}

void RootScanBindData::SelectEmptyMode()
{
    scan_mode.emplace<RootEmptyScanMode>();
}

} // namespace duckdb::rootlake::direct
