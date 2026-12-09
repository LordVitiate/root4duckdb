#include "root4duckdb/index/root_index_basket_accumulator.hpp"

#include <algorithm>
#include <cmath>

namespace duckdb::rootlake
{

RootIndexBasketAccumulator::RootIndexBasketAccumulator(uint32_t bloom_bytes, double bloom_fpr, uint32_t id)
    : basket_id(id), bloom_enabled(bloom_bytes != 0), bloom(bloom_bytes, bloom_fpr)
{
}

void RootIndexBasketAccumulator::Add(const RootNumericBuffer& values, bool statistics_enabled)
{
    value_count += values.size();
    if (!statistics_enabled)
    {
        return;
    }
    values.Visit([&](const auto& native)
    {
        for (const auto value : native)
        {
            const double number = static_cast<double>(value);
            if (std::isnan(number))
            {
                ++nan_count;
                continue;
            }
            if (std::isinf(number))
            {
                if (number > 0)
                {
                    ++pos_inf_count;
                }
                else
                {
                    ++neg_inf_count;
                }
                continue;
            }
            min_value = std::min(min_value, number);
            max_value = std::max(max_value, number);
            if (bloom_enabled)
            {
                bloom.Add(number);
            }
            ++finite_count;
        }
    });
}

} // namespace duckdb::rootlake
