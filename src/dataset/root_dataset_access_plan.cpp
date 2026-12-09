#include "root4duckdb/dataset/root_dataset_access_plan.hpp"

namespace duckdb::rootlake
{

void ValidateDatasetAccessPlan(const SchemaBinding& schema, const std::vector<PathLevel>& actual)
{
    if (actual.size() != schema.expected_levels.size())
    {
        throw IOException("ROOT access plan depth differs from indexed schema " + schema.schema_id);
    }
    for (idx_t i = 0; i < actual.size(); ++i)
    {
        const auto& expected = schema.expected_levels[i];
        if (actual[i].name != expected.name || PrimitiveBaseType(actual[i].type) != PrimitiveBaseType(expected.type) ||
            actual[i].offset_in_parent != expected.offset_in_parent || actual[i].is_pointer != expected.is_pointer ||
            actual[i].is_container != expected.is_container || actual[i].is_fixed_array != expected.is_fixed_array ||
            actual[i].fixed_array_length != expected.fixed_array_length ||
            actual[i].array_dimensions != expected.array_dimensions || actual[i].element_size != expected.element_size)
        {
            throw IOException("ROOT streamer layout changed at level " + std::to_string(i) + " for schema " +
                              schema.schema_id);
        }
    }
}

} // namespace duckdb::rootlake
