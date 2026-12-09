#include "reader_benchmark.hpp"

#include "benchmark/benchmark.h"
#include "duckdb.h"
#include "duckdb_static_extension.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

extern "C" int32_t duckdb_extension_loadable_extensions_describe(duckdb_extension_descriptor *);
extern "C" int32_t duckdb_extension_core_functions_describe(duckdb_extension_descriptor *);

namespace fs = std::filesystem;

namespace root4duckdb::benchmarking
{
namespace
{

struct Options
{
    fs::path data;
    fs::path extension;
    fs::path dictionary;
    fs::path files;
    std::string path_prefix;
    std::string column;
    std::string suite;
    std::string label = "External_ROOT";
    std::vector<int> threads{1, 4, 14};
    bool validate_only = false;
};

struct Aggregate
{
    int64_t rows = 0;
    double sum = 0.0;
};

struct QueryResult final
{
    duckdb_result value{};

    QueryResult() = default;
    QueryResult(const QueryResult&) = delete;
    QueryResult& operator=(const QueryResult&) = delete;

    ~QueryResult() noexcept
    {
        duckdb_destroy_result(&value);
    }
};

struct ConfigHandle final
{
    duckdb_config value = nullptr;

    ConfigHandle()
    {
        if (duckdb_create_config(&value) != DuckDBSuccess)
        {
            throw std::runtime_error("cannot create DuckDB configuration");
        }
    }

    ConfigHandle(const ConfigHandle&) = delete;
    ConfigHandle& operator=(const ConfigHandle&) = delete;

    ~ConfigHandle() noexcept
    {
        if (value) duckdb_destroy_config(&value);
    }
};

struct DuckDbStringDeleter final
{
    void operator()(char* value) const noexcept
    {
        if (value) duckdb_free(value);
    }
};

class Database final
{
  public:
    explicit Database(const fs::path& extension)
    {
        if (duckdb_register_static_extension(duckdb_extension_loadable_extensions_describe) != 0)
        {
            throw std::runtime_error("cannot register DuckDB loadable-extension support");
        }
        if (duckdb_register_static_extension(duckdb_extension_core_functions_describe) != 0)
        {
            throw std::runtime_error("cannot register DuckDB core_functions");
        }

        ConfigHandle config;
        if (duckdb_set_config(config.value, "allow_unsigned_extensions", "true") != DuckDBSuccess)
        {
            throw std::runtime_error("cannot enable unsigned extensions");
        }
        if (duckdb_set_config(config.value, "autoinstall_known_extensions", "false") != DuckDBSuccess)
        {
            throw std::runtime_error("cannot disable DuckDB extension autoinstall");
        }

        char* raw_error = nullptr;
        const auto status = duckdb_open_ext(":memory:", &database_, config.value, &raw_error);
        const std::unique_ptr<char, DuckDbStringDeleter> error(raw_error);
        if (status != DuckDBSuccess)
        {
            const std::string message = error ? error.get() : "unknown error";
            Close();
            throw std::runtime_error("cannot open DuckDB: " + message);
        }
        try
        {
            if (duckdb_connect(database_, &connection_) != DuckDBSuccess)
            {
                throw std::runtime_error("cannot connect to DuckDB");
            }
            Execute("LOAD " + Quote(extension.string()));
            Execute("SET preserve_insertion_order=false");
        }
        catch (...)
        {
            Close();
            throw;
        }
    }

    ~Database() noexcept
    {
        Close();
    }

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    void Configure(int threads)
    {
        Execute("SET threads=" + std::to_string(threads));
        Execute("SET root_max_in_flight_files=" + std::to_string(std::max(threads, 2)));
    }

    void Explain(const std::string& sql)
    {
        Execute("EXPLAIN " + sql);
    }

    Aggregate QueryAggregate(const std::string& sql)
    {
        QueryResult result;
        if (duckdb_query(connection_, sql.c_str(), &result.value) != DuckDBSuccess)
        {
            throw std::runtime_error(ResultError(result.value));
        }
        if (duckdb_row_count(&result.value) != 1 || duckdb_column_count(&result.value) < 2)
        {
            throw std::runtime_error("benchmark query must return one count,sum row");
        }
        return {duckdb_value_int64(&result.value, 0, 0), duckdb_value_double(&result.value, 1, 0)};
    }

    std::string QueryText(const std::string& sql)
    {
        QueryResult result;
        if (duckdb_query(connection_, sql.c_str(), &result.value) != DuckDBSuccess)
        {
            throw std::runtime_error(ResultError(result.value));
        }
        std::string text;
        const auto rows = duckdb_row_count(&result.value);
        const auto columns = duckdb_column_count(&result.value);
        using RowIndex = std::remove_cv_t<decltype(rows)>;
        using ColumnIndex = std::remove_cv_t<decltype(columns)>;
        for (RowIndex row = 0; row < rows; ++row)
        {
            for (ColumnIndex column = 0; column < columns; ++column)
            {
                std::unique_ptr<char, DuckDbStringDeleter> value(duckdb_value_varchar(&result.value, column, row));
                if (value)
                {
                    if (!text.empty()) text += '\n';
                    text += value.get();
                }
            }
        }
        return text;
    }

    static std::string Quote(const std::string& value)
    {
        std::string quoted = "'";
        for (const char character : value)
        {
            if (character == '\'') quoted += "''";
            else quoted += character;
        }
        return quoted + "'";
    }

  private:
    static std::string ResultError(duckdb_result& result)
    {
        const char* error = duckdb_result_error(&result);
        return error ? error : "unknown DuckDB error";
    }

    void Execute(const std::string& sql)
    {
        QueryResult result;
        if (duckdb_query(connection_, sql.c_str(), &result.value) != DuckDBSuccess)
        {
            throw std::runtime_error(ResultError(result.value));
        }
    }

    void Close() noexcept
    {
        if (connection_) duckdb_disconnect(&connection_);
        if (database_) duckdb_close(&database_);
    }

    duckdb_database database_ = nullptr;
    duckdb_connection connection_ = nullptr;
};

enum class ScenarioKind
{
    Object,
    WideObject,
    CompassPhysical,
    Spd
};

struct Scenario
{
    const char* directory;
    const char* label;
    ScenarioKind kind;
};

enum class ExpectedRoute
{
    ANY,
    SERIALIZED,
    OBJECT
};

struct RouteMetrics
{
    uint64_t serialized_entries = 0;
    uint64_t object_entries = 0;
    uint64_t validation_entries = 0;
    uint64_t exact_bindings = 0;
    uint64_t ancestor_bindings = 0;
    uint64_t proxy_bindings = 0;
    uint64_t object_bindings = 0;
    uint64_t basket_bytes = 0;
    uint64_t entry_bytes = 0;
    uint64_t input_files = 0;
    uint64_t physical_read_bytes = 0;
};

struct Spec
{
    std::string name;
    std::string group;
    std::string sql;
    int threads = 1;
    bool filtered = false;
    uint64_t dataset_bytes = 0;
    ExpectedRoute route = ExpectedRoute::ANY;
};

constexpr Scenario SCENARIOS[] = {
    {"compass_object_mixed", "COMPASS_Object_Mixed", ScenarioKind::Object},
    {"compass_object_small", "COMPASS_Object_Small", ScenarioKind::Object},
    {"compass_object_large", "COMPASS_Object_Large", ScenarioKind::Object},
    {"compass_object_dense", "COMPASS_Object_HighMultiplicity", ScenarioKind::Object},
    {"compass_object_split99", "COMPASS_Wide_Split99", ScenarioKind::WideObject},
    {"compass_object_split99_dense", "COMPASS_Wide_Split99_HighMultiplicity", ScenarioKind::WideObject},
    {"compass_many_files", "COMPASS_Physical_ManyFiles", ScenarioKind::CompassPhysical},
    {"spd_many_files", "SPD_ManyFiles", ScenarioKind::Spd},
    {"spd_dense", "SPD_HighMultiplicity", ScenarioKind::Spd},
};

std::string Env(const char* name)
{
    const char* value = std::getenv(name);
    return value ? value : "";
}

std::vector<int> ParseThreads(const std::string& value)
{
    std::vector<int> threads;
    std::set<int> seen;
    size_t begin = 0;
    while (begin <= value.size())
    {
        const auto end = value.find(',', begin);
        const auto token = value.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
        int parsed = 0;
        const auto result = std::from_chars(token.data(), token.data() + token.size(), parsed);
        if (result.ec != std::errc() || result.ptr != token.data() + token.size() || parsed < 1)
        {
            throw std::invalid_argument("invalid --root4duckdb-threads value: " + value);
        }
        if (seen.insert(parsed).second) threads.push_back(parsed);
        if (end == std::string::npos) break;
        begin = end + 1;
    }
    if (threads.empty()) throw std::invalid_argument("thread list must not be empty");
    return threads;
}

Options ParseOptions(int& argc, char** argv)
{
    Options options;
    options.data = Env("ROOT4DUCKDB_BENCH_DATA");
    options.extension = Env("ROOT4DUCKDB_BENCH_EXTENSION");
    options.dictionary = Env("ROOT4DUCKDB_BENCH_DICTIONARY");
    options.files = Env("ROOT4DUCKDB_BENCH_FILES");
    options.path_prefix = Env("ROOT4DUCKDB_BENCH_PATH");
    options.column = Env("ROOT4DUCKDB_BENCH_COLUMN");
    options.suite = Env("ROOT4DUCKDB_BENCH_SUITE");
    const auto env_threads = Env("ROOT4DUCKDB_BENCH_THREADS");
    if (!env_threads.empty()) options.threads = ParseThreads(env_threads);

    int output = 1;
    for (int input = 1; input < argc; ++input)
    {
        const std::string argument = argv[input];
        const auto value = [&](const std::string& prefix) -> std::string
        {
            return argument.rfind(prefix, 0) == 0 ? argument.substr(prefix.size()) : "";
        };

        if (argument.rfind("--root4duckdb-data=", 0) == 0) options.data = value("--root4duckdb-data=");
        else if (argument.rfind("--root4duckdb-extension=", 0) == 0) options.extension = value("--root4duckdb-extension=");
        else if (argument.rfind("--root4duckdb-dictionary=", 0) == 0) options.dictionary = value("--root4duckdb-dictionary=");
        else if (argument.rfind("--root4duckdb-files=", 0) == 0) options.files = value("--root4duckdb-files=");
        else if (argument.rfind("--root4duckdb-path=", 0) == 0) options.path_prefix = value("--root4duckdb-path=");
        else if (argument.rfind("--root4duckdb-column=", 0) == 0) options.column = value("--root4duckdb-column=");
        else if (argument.rfind("--root4duckdb-suite=", 0) == 0) options.suite = value("--root4duckdb-suite=");
        else if (argument.rfind("--root4duckdb-label=", 0) == 0) options.label = value("--root4duckdb-label=");
        else if (argument.rfind("--root4duckdb-threads=", 0) == 0) options.threads = ParseThreads(value("--root4duckdb-threads="));
        else if (argument == "--root4duckdb-validate-only") options.validate_only = true;
        else argv[output++] = argv[input];
    }
    argc = output;

    const fs::path executable = fs::absolute(argv[0]).parent_path();
    if (options.extension.empty()) options.extension = executable / "root.duckdb_extension";
    if (options.dictionary.empty() && options.files.empty()) options.dictionary = executable / "libroot_bench_fixture_types.so";
    if (options.data.empty() && options.files.empty()) throw std::invalid_argument("--root4duckdb-data=DIR or --root4duckdb-files=LIST is required");
    if (!fs::is_regular_file(options.extension)) throw std::invalid_argument("extension not found: " + options.extension.string());
    if (!options.data.empty() && !fs::is_directory(options.data)) throw std::invalid_argument("benchmark data directory not found: " + options.data.string());
    if (!options.files.empty())
    {
        if (!fs::is_regular_file(options.files)) throw std::invalid_argument("ROOT file list not found: " + options.files.string());
        if (!options.suite.empty() && options.suite != "compass-depth")
            throw std::invalid_argument("unsupported --root4duckdb-suite: " + options.suite);
        if (options.suite.empty() && options.path_prefix.empty())
            throw std::invalid_argument("--root4duckdb-path or --root4duckdb-suite is required with --root4duckdb-files");
        if (options.suite.empty() && options.column.empty())
            throw std::invalid_argument("--root4duckdb-column is required without --root4duckdb-suite");
        if (!options.suite.empty() && options.dictionary.empty())
            throw std::invalid_argument("--root4duckdb-dictionary is required with --root4duckdb-suite");
    }
    return options;
}

bool HasRootFiles(const fs::path& directory)
{
    if (!fs::is_directory(directory)) return false;
    for (const auto& entry : fs::directory_iterator(directory))
    {
        if (entry.is_regular_file() && entry.path().extension() == ".root") return true;
    }
    return false;
}

uint64_t DatasetBytes(const fs::path& directory)
{
    uint64_t bytes = 0;
    for (const auto& entry : fs::directory_iterator(directory))
    {
        if (entry.is_regular_file() && entry.path().extension() == ".root")
        {
            bytes += static_cast<uint64_t>(entry.file_size());
        }
    }
    return bytes;
}

uint64_t FileListBytes(const fs::path& list)
{
    std::ifstream input(list);
    if (!input) throw std::invalid_argument("cannot read ROOT file list: " + list.string());
    uint64_t bytes = 0;
    std::string line;
    while (std::getline(input, line))
    {
        const auto begin = line.find_first_not_of(" \t\r");
        if (begin == std::string::npos || line[begin] == '#') continue;
        const auto end = line.find_last_not_of(" \t\r");
        const fs::path path = line.substr(begin, end - begin + 1);
        std::error_code error;
        const auto size = fs::file_size(path, error);
        if (!error) bytes += static_cast<uint64_t>(size);
    }
    return bytes;
}

struct ExternalWorkload
{
    std::string label;
    std::string path;
    std::string column;
};

std::vector<ExternalWorkload> ExternalWorkloads(const Options& options)
{
    if (options.suite.empty())
    {
        return {{"Full", options.path_prefix, options.column}};
    }
    return {
        {"L1_TrackScalar_chi2tot", "/PaEvent/vecTrack/chi2tot", "chi2tot"},
        {"L1_TrackFixed13_expected", "/PaEvent/vecTrack/expected", "expected"},
        {"L2_TParFixed6_Par", "/PaEvent/vecTrack/vecTPar/Par", "Par"},
        {"L2_TParFixed15_Cov", "/PaEvent/vecTrack/vecTPar/Cov", "Cov"},
        {"L2_TrackVector_vecRich", "/PaEvent/vecTrack/vecRich/value", "value"},
    };
}

std::string ExternalRelation(const Options& options, const ExternalWorkload& workload, const std::string& mode)
{
    std::string relation = "read_root(" + Database::Quote("@" + options.files.string());
    if (!options.dictionary.empty()) relation += ", dictionary := " + Database::Quote(options.dictionary.string());
    relation += ", path_prefix := " + Database::Quote(workload.path) +
                ", reader_mode := " + Database::Quote(mode) + ", raw_validation_entries := 4)";
    return relation;
}

std::vector<Spec> BuildExternalSpecs(const Options& options)
{
    const auto bytes = FileListBytes(options.files);
    const auto workloads = ExternalWorkloads(options);
    std::vector<Spec> specs;
    for (const auto& workload : workloads)
    {
        const std::string group = options.label + "/" + workload.label;
        for (const int threads : options.threads)
        {
            for (const std::string mode : {"auto", "serialized", "object"})
            {
                const auto route = mode == "serialized" ? ExpectedRoute::SERIALIZED :
                                   mode == "object" ? ExpectedRoute::OBJECT : ExpectedRoute::ANY;
                specs.push_back({"ROOTReader/" + group + "/" + mode + "/T" + std::to_string(threads),
                                 group,
                                 "SELECT count(*)::BIGINT, sum(" + workload.column + "::DOUBLE) FROM " +
                                     ExternalRelation(options, workload, mode),
                                 threads, false, bytes, route});
            }
        }
    }
    return specs;
}

std::string Relation(const Options& options, const Scenario& scenario, const std::string& mode)
{
    const auto directory = options.data / scenario.directory;
    if (scenario.kind == ScenarioKind::Object || scenario.kind == ScenarioKind::WideObject)
    {
        const auto pattern = (directory / "compass_object_*.root").string();
        const auto root_class = scenario.kind == ScenarioKind::WideObject ? "R4DCompassWideEvent" : "R4DCompassEvent";
        return "read_root(" + Database::Quote(pattern) + ", dictionary := " + Database::Quote(options.dictionary.string()) +
               ", path_prefix := '/" + root_class + "/vecTrack', reader_mode := " + Database::Quote(mode) +
               ", raw_validation_entries := 4)";
    }
    if (scenario.kind == ScenarioKind::CompassPhysical)
    {
        return "read_root(" + Database::Quote((directory / "compass_*.root").string()) +
               ", path_prefix := '/PaEvent/vecTrack/chi2tot')";
    }
    return "read_root(" + Database::Quote((directory / "spd_*.root").string()) +
           ", path_prefix := '/spdsim/MCTracks/fPx')";
}

std::vector<Spec> BuildSpecs(const Options& options)
{
    if (!options.files.empty()) return BuildExternalSpecs(options);
    std::vector<Spec> specs;
    for (const auto& scenario : SCENARIOS)
    {
        const auto directory = options.data / scenario.directory;
        if (!HasRootFiles(directory)) continue;
        const bool object_scenario = scenario.kind == ScenarioKind::Object || scenario.kind == ScenarioKind::WideObject;
        if (object_scenario && !fs::is_regular_file(options.dictionary))
        {
            throw std::invalid_argument("benchmark dictionary not found: " + options.dictionary.string());
        }

        const auto bytes = DatasetBytes(directory);
        for (const int threads : options.threads)
        {
            if (object_scenario)
            {
                for (const std::string mode : {"auto", "serialized", "object"})
                {
                    const auto relation = Relation(options, scenario, mode);
                    specs.push_back({"ROOTReader/" + std::string(scenario.label) + "/Full/" + mode + "/T" + std::to_string(threads),
                                     std::string(scenario.label) + "/Full", "SELECT count(*)::BIGINT, sum(chi2tot::DOUBLE) FROM " + relation,
                                     threads, false, bytes,
                                     mode == "object" ? ExpectedRoute::OBJECT : ExpectedRoute::SERIALIZED});
                }
                const auto relation = Relation(options, scenario, "auto");
                specs.push_back({"ROOTReader/" + std::string(scenario.label) + "/Chi2Lt5p2/auto/T" + std::to_string(threads),
                                 std::string(scenario.label) + "/Chi2Lt5p2",
                                 "SELECT count(*)::BIGINT, sum(chi2tot::DOUBLE) FROM " + relation + " WHERE chi2tot < 5.2",
                                 threads, true, bytes, ExpectedRoute::SERIALIZED});
                if (scenario.kind == ScenarioKind::Object)
                {
                    const auto pattern = (directory / "compass_object_*.root").string();
                    const auto cov = "read_root(" + Database::Quote(pattern) + ", dictionary := " +
                                     Database::Quote(options.dictionary.string()) +
                                     ", path_prefix := '/R4DCompassEvent/vecTrack/vecTPar/Cov', reader_mode := 'serialized', raw_validation_entries := 4)";
                    specs.push_back({"ROOTReader/" + std::string(scenario.label) + "/CovIdx_0_3_5/serialized/T" + std::to_string(threads),
                                     std::string(scenario.label) + "/CovIdx_0_3_5",
                                     "SELECT count(*)::BIGINT, sum(Cov::DOUBLE) FROM " + cov + " WHERE Cov_idx IN (0,3,5)",
                                     threads, true, bytes, ExpectedRoute::SERIALIZED});
                }
            }
            else
            {
                const auto relation = Relation(options, scenario, "auto");
                const std::string column = scenario.kind == ScenarioKind::Spd ? "fPx" : "chi2tot";
                specs.push_back({"ROOTReader/" + std::string(scenario.label) + "/Full/auto/T" + std::to_string(threads),
                                 std::string(scenario.label) + "/Full",
                                 "SELECT count(*)::BIGINT, sum(" + column + "::DOUBLE) FROM " + relation,
                                 threads, false, bytes});
                const bool spd = scenario.kind == ScenarioKind::Spd;
                const std::string threshold = spd ? "0.01" : "5.2";
                const std::string filter_name = spd ? "PxLt0p01" : "Chi2Lt5p2";
                specs.push_back({"ROOTReader/" + std::string(scenario.label) + "/" + filter_name + "/auto/T" + std::to_string(threads),
                                 std::string(scenario.label) + "/" + filter_name,
                                 "SELECT count(*)::BIGINT, sum(" + column + "::DOUBLE) FROM " + relation + " WHERE " + column + " < " + threshold,
                                 threads, true, bytes});
            }
        }
    }
    if (specs.empty()) throw std::invalid_argument("no benchmark ROOT files found under " + options.data.string());
    return specs;
}

bool Equivalent(const Aggregate& left, const Aggregate& right)
{
    if (left.rows != right.rows) return false;
    const double scale = std::max({1.0, std::abs(left.sum), std::abs(right.sum)});
    return std::abs(left.sum - right.sum) <= scale * 1e-9;
}

uint64_t ExplainMetric(const std::string& text, const std::string& name, bool required = true)
{
    const auto label = text.find(name);
    if (label == std::string::npos)
    {
        if (!required) return 0;
        throw std::runtime_error("EXPLAIN ANALYZE has no metric: " + name);
    }
    const auto begin = text.find_first_of("0123456789", label + name.size());
    if (begin == std::string::npos)
    {
        if (!required) return 0;
        throw std::runtime_error("EXPLAIN ANALYZE metric has no value: " + name);
    }
    const auto end = text.find_first_not_of("0123456789", begin);
    uint64_t value = 0;
    const auto parsed = std::from_chars(text.data() + begin, text.data() + (end == std::string::npos ? text.size() : end), value);
    if (parsed.ec != std::errc())
    {
        if (!required) return 0;
        throw std::runtime_error("cannot parse EXPLAIN ANALYZE metric: " + name);
    }
    return value;
}

RouteMetrics ValidateRoute(Database& database, const Spec& spec)
{
    const auto plan = database.QueryText("EXPLAIN ANALYZE " + spec.sql);
    RouteMetrics metrics;
    metrics.serialized_entries = ExplainMetric(plan, "Serialized Entry Calls");
    metrics.object_entries = ExplainMetric(plan, "Object Fallback Entries");
    metrics.validation_entries = ExplainMetric(plan, "Object Validation Entries");
    metrics.exact_bindings = ExplainMetric(plan, "Serialized Exact Bindings", false);
    metrics.ancestor_bindings = ExplainMetric(plan, "Serialized Ancestor Bindings", false);
    metrics.proxy_bindings = ExplainMetric(plan, "Serialized Proxy Bindings", false);
    metrics.object_bindings = ExplainMetric(plan, "Serialized Object Bindings", false);
    metrics.basket_bytes = ExplainMetric(plan, "Serialized Basket Bytes");
    metrics.entry_bytes = ExplainMetric(plan, "Serialized Entry Bytes");
    metrics.input_files = ExplainMetric(plan, "ROOT Input Files");
    metrics.physical_read_bytes = ExplainMetric(plan, "ROOT Completed File Read Bytes", false);
    if (spec.route == ExpectedRoute::SERIALIZED && (metrics.serialized_entries == 0 || metrics.object_entries != 0))
    {
        throw std::runtime_error("serialized benchmark did not stay on serialized route: " + spec.name);
    }
    if (spec.route == ExpectedRoute::OBJECT && (metrics.serialized_entries != 0 || metrics.object_entries == 0))
    {
        throw std::runtime_error("object benchmark did not stay on object route: " + spec.name);
    }
    return metrics;
}

void Validate(Database& database, const std::vector<Spec>& specs)
{
    std::map<std::string, Aggregate> expected;
    for (const auto& spec : specs)
    {
        database.Configure(spec.threads);
        database.Explain(spec.sql);
        (void)ValidateRoute(database, spec);
        const auto result = database.QueryAggregate(spec.sql);
        const auto [it, inserted] = expected.emplace(spec.group, result);
        if (!inserted && !Equivalent(it->second, result))
        {
            throw std::runtime_error("validation mismatch in " + spec.group);
        }
    }
    std::cout << "[OK] validated " << specs.size() << " benchmark variants across " << expected.size() << " result groups\n";
}

void RunBenchmark(benchmark::State& state, Database& database, const Spec& spec,
                  std::map<std::string, Aggregate>& references)
{
    Aggregate expected;
    bool initialized = false;
    bool paused = false;
    try
    {
        for (auto _ : state)
        {
            if (!initialized)
            {
                state.PauseTiming();
                paused = true;
                database.Configure(spec.threads);
                database.Explain(spec.sql);
                const auto route = ValidateRoute(database, spec);
                expected = database.QueryAggregate(spec.sql);
                const auto [reference, inserted] = references.emplace(spec.group, expected);
                if (!inserted && !Equivalent(reference->second, expected))
                {
                    throw std::runtime_error("validation mismatch in " + spec.group);
                }
                state.counters["DatasetGiB"] = static_cast<double>(spec.dataset_bytes) / (1024.0 * 1024.0 * 1024.0);
                state.counters["InputFiles"] = static_cast<double>(route.input_files);
                state.counters["PhysicalReadGiB"] = static_cast<double>(route.physical_read_bytes) / (1024.0 * 1024.0 * 1024.0);
                state.counters["SerializedEntries"] = static_cast<double>(route.serialized_entries);
                state.counters["ObjectEntries"] = static_cast<double>(route.object_entries);
                state.counters["ValidationEntries"] = static_cast<double>(route.validation_entries);
                state.counters["ExactBindings"] = static_cast<double>(route.exact_bindings);
                state.counters["AncestorBindings"] = static_cast<double>(route.ancestor_bindings);
                state.counters["ProxyBindings"] = static_cast<double>(route.proxy_bindings);
                state.counters["ObjectBindings"] = static_cast<double>(route.object_bindings);
                state.counters["SerializedBasketMiB"] = static_cast<double>(route.basket_bytes) / (1024.0 * 1024.0);
                state.counters["SerializedEntryMiB"] = static_cast<double>(route.entry_bytes) / (1024.0 * 1024.0);
                state.counters["DuckDBThreads"] = static_cast<double>(spec.threads);
                if (spec.filtered) state.counters["SelectedRows"] = static_cast<double>(expected.rows);
                else state.counters["Rows"] = static_cast<double>(expected.rows);
                state.ResumeTiming();
                paused = false;
                initialized = true;
            }

            auto result = database.QueryAggregate(spec.sql);
            if (!Equivalent(expected, result))
            {
                state.SkipWithError("query result changed between benchmark iterations");
                break;
            }
            benchmark::DoNotOptimize(result.rows);
            benchmark::DoNotOptimize(result.sum);
        }
        if (initialized && !spec.filtered && expected.rows > 0)
        {
            const auto iterations = state.iterations();
            if (iterations <= std::numeric_limits<int64_t>::max() / expected.rows)
            {
                state.SetItemsProcessed(expected.rows * iterations);
            }
        }
    }
    catch (const std::exception& error)
    {
        if (paused) state.ResumeTiming();
        state.SkipWithError(error.what());
    }
}

} // namespace

int RunReaderBenchmark(int argc, char** argv)
{
    try
    {
        auto options = ParseOptions(argc, argv);
        Database database(options.extension);
        const auto specs = BuildSpecs(options);

        std::map<std::string, Aggregate> references;
        if (!options.validate_only)
        {
            for (const auto& spec : specs)
            {
                benchmark::RegisterBenchmark(spec.name.c_str(), [&database, &references, spec](benchmark::State& state)
                                             { RunBenchmark(state, database, spec, references); })
                    ->MeasureProcessCPUTime()
                    ->UseRealTime()
                    ->Unit(benchmark::kMillisecond);
            }
        }

        benchmark::Initialize(&argc, argv);
        struct ShutdownGuard final
        {
            ~ShutdownGuard() noexcept
            {
                benchmark::Shutdown();
            }
        } shutdown_guard;

        if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 2;
        if (options.validate_only)
        {
            Validate(database, specs);
            return 0;
        }

        benchmark::RunSpecifiedBenchmarks();
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "[ERROR] " << error.what() << '\n';
        return 1;
    }
}


} // namespace root4duckdb::benchmarking
