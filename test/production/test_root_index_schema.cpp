#include "root4duckdb/index/root_index_schema.hpp"

#include <cassert>
#include <set>
#include <string>

using namespace duckdb::rootlake;

int main()
{
    for (const std::string table : {"files", "schemas", "access", "baskets",
                                    "path_sources", "snapshots", "commits", "generation_sources"})
    {
        std::set<int32_t> ids;
        std::set<std::string> names;
        for (const auto& field : RootIndexFields(table))
        {
            assert(field.id > 0 && ids.insert(field.id).second);
            assert(names.insert(field.name).second);
            assert(std::string(field.PhysicalType()) != "UBIGINT");
            assert(std::string(field.PhysicalType()) != "UINTEGER");
        }
        assert(RootIndexFieldIdsSQL(table).find(": 1") != std::string::npos);
    }
    assert(RootIndexPartitionField("files")->id == 8);
    assert(RootIndexPartitionField("baskets")->id == 4);
    assert(RootIndexPartitionField("schemas") == nullptr);
    assert(RootIndexPartitionField("generation_sources")->id == 6);
    assert(RootIndexParquetProjection("generation_sources").find("CAST(event_base AS BIGINT)") != std::string::npos);
    assert(RootIndexFields("files").at(8).id == 9);
    assert(std::string(RootIndexFields("files").at(8).name) == "event_base");
    assert(RootIndexParquetProjection("files").find("CAST(event_base AS BIGINT) AS event_base") != std::string::npos);
    assert(RootIndexFields("baskets").at(24).id == 25);
    assert(std::string(RootIndexFields("baskets").at(24).name) == "section_map");
    assert(RootIndexParquetProjection("snapshots").find("CAST(record_count AS BIGINT)") != std::string::npos);
}
