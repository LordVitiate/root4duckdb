#include "root4duckdb/histogram/root_histogram_binder.hpp"
#include "root4duckdb/histogram/root_histogram_internal.hpp"

#include "duckdb/common/exception.hpp"

namespace duckdb::rootlake
{
namespace
{

bool EndsWith(const std::string& value, const std::string& suffix)
{
    return value.size() >= suffix.size() && value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

bool RootHistogramBinder::TryBind(TFile& file, const RootPath& requested_path,
                                  std::optional<std::reference_wrapper<TObject>> exact_object,
                                  RootHistogramBinding& binding, std::unique_ptr<TH1>& histogram) const
{
    if (requested_path.Empty())
    {
        return false;
    }
    std::string object_key = requested_path.ObjectKey();
    RootHistogramView view = RootHistogramView::BINS;
    TObject* object = exact_object ? &exact_object->get() : nullptr;
    auto* root_histogram = dynamic_cast<TH1*>(object);
    if (!root_histogram)
    {
        struct Suffix
        {
            const char* text;
            RootHistogramView view;
        };
        static const Suffix suffixes[] = {
            {"/bins", RootHistogramView::BINS}, {"/axes", RootHistogramView::AXES}, {"/meta", RootHistogramView::META}};
        for (const auto& suffix : suffixes)
        {
            const std::string suffix_text = suffix.text;
            if (!EndsWith(object_key, suffix_text) || object_key.size() <= suffix_text.size())
            {
                continue;
            }
            const auto candidate = object_key.substr(0, object_key.size() - suffix_text.size());
            object = file.Get(candidate.c_str());
            root_histogram = dynamic_cast<TH1*>(object);
            if (root_histogram)
            {
                object_key = candidate;
                view = suffix.view;
                break;
            }
        }
    }
    if (!root_histogram)
    {
        return false;
    }
    if (root_histogram->InheritsFrom("TH2Poly"))
    {
        throw NotImplementedException(
            "TH2Poly requires a polygon-bin adapter; rectangular TH1/TH2/TH3 flattening is not valid");
    }
    auto* clone = dynamic_cast<TH1*>(root_histogram->Clone());
    if (!clone)
    {
        throw IOException("Failed to clone ROOT histogram " + requested_path.Canonical());
    }
    clone->SetDirectory(nullptr);
    histogram.reset(clone);
    binding.object_path = RootPath(object_key).Canonical();
    binding.class_name = clone->ClassName();
    binding.view = view;
    binding.dimension = clone->GetDimension();
    binding.is_profile = histogram_detail::IsProfile(*clone);
    switch (view)
    {
    case RootHistogramView::BINS:
        binding.schema = histogram_detail::BinSchema();
        binding.row_count = static_cast<uint64_t>(clone->GetNcells());
        break;
    case RootHistogramView::AXES:
        binding.schema = histogram_detail::AxisSchema();
        binding.row_count = static_cast<uint64_t>(binding.dimension);
        break;
    case RootHistogramView::META:
        binding.schema = histogram_detail::MetaSchema();
        binding.row_count = 1;
        break;
    }
    return true;
}

} // namespace duckdb::rootlake
