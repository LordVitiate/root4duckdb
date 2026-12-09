#include "root4duckdb/dataset/root_dataset_scan_types.hpp"

#include <memory>
#include <string>
#include <vector>

int main()
{
    using duckdb::rootlake::RootBasketTask;
    auto section_map = std::make_shared<const std::string>(1024 * 1024, 'x');
    RootBasketTask seed;
    seed.section_map = section_map;
    std::vector<RootBasketTask> tasks(200000, seed);
    for (const auto& task : tasks)
    {
        if (!task.section_map || task.section_map.get() != section_map.get())
        {
            return 1;
        }
    }
    return section_map.use_count() == tasks.size() + 2 ? 0 : 2;
}
