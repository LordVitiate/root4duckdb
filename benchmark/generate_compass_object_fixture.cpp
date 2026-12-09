#include "BenchEvent.hpp"

#include "TBranch.h"
#include "TFile.h"
#include "TObjArray.h"
#include "TTree.h"

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unistd.h>

namespace fs = std::filesystem;

namespace
{

struct Settings
{
    fs::path output = fs::path("/tmp") / ("root4duckdb-bench-object-" + std::to_string(getuid()));
    int64_t events = 1000;
    int64_t files = 1;
    int64_t tracks_min = 8;
    int64_t tracks_max = 32;
    int64_t tpars = 3;
    int64_t payload_values = 0;
    int64_t initial_basket = 32000;
    int64_t large_basket = 25600000;
    int64_t switch_entry = 8190;
    int64_t flush_entries = 8190;
    int64_t split_level = 1;
    int64_t compression = 6;
    int64_t seed = 42;
};

int64_t Number(const std::string& value, int64_t minimum, int64_t maximum)
{
    int64_t parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc() || result.ptr != value.data() + value.size() || parsed < minimum || parsed > maximum)
    {
        throw std::invalid_argument("invalid numeric argument: " + value);
    }
    return parsed;
}

Settings Parse(int argc, char** argv)
{
    Settings settings;
    for (int i = 1; i < argc; i += 2)
    {
        const std::string flag(argv[i]);
        if (flag == "--help")
        {
            std::cout << "--out DIR --events N --files N --tracks-min N --tracks-max N --tpars N "
                         "--initial-basket BYTES --large-basket BYTES --switch-entry N --flush-entries N "
                         "--split-level N --payload-values N --compression 0..9 --seed N\n";
            std::exit(0);
        }
        if (i + 1 >= argc) throw std::invalid_argument("missing value for " + flag);
        const std::string value(argv[i + 1]);
        if (flag == "--out") settings.output = value;
        else if (flag == "--events") settings.events = Number(value, 1, 100000000);
        else if (flag == "--files") settings.files = Number(value, 1, 10000);
        else if (flag == "--tracks-min") settings.tracks_min = Number(value, 1, 100000);
        else if (flag == "--tracks-max") settings.tracks_max = Number(value, 1, 100000);
        else if (flag == "--tpars") settings.tpars = Number(value, 1, 1000);
        else if (flag == "--payload-values") settings.payload_values = Number(value, 0, 1000000);
        else if (flag == "--initial-basket") settings.initial_basket = Number(value, 1024, 100000000);
        else if (flag == "--large-basket") settings.large_basket = Number(value, 1024, 100000000);
        else if (flag == "--switch-entry") settings.switch_entry = Number(value, 0, 100000000);
        else if (flag == "--flush-entries") settings.flush_entries = Number(value, 1, 100000000);
        else if (flag == "--split-level") settings.split_level = Number(value, 0, 99);
        else if (flag == "--compression") settings.compression = Number(value, 0, 9);
        else if (flag == "--seed") settings.seed = Number(value, 0, 2147483647);
        else throw std::invalid_argument("unknown argument: " + flag);
    }
    if (settings.tracks_min > settings.tracks_max) throw std::invalid_argument("tracks-min must not exceed tracks-max");
    return settings;
}

bool HasBranchSuffix(TObjArray* branches, const std::string& suffix)
{
    if (!branches) return false;
    for (int i = 0; i < branches->GetEntries(); ++i)
    {
        auto* branch = dynamic_cast<TBranch*>(branches->At(i));
        if (!branch) continue;
        const std::string name = branch->GetName() ? branch->GetName() : "";
        if (name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) return true;
        if (HasBranchSuffix(branch->GetListOfBranches(), suffix)) return true;
    }
    return false;
}

void Verify(const fs::path& path, const Settings& settings)
{
    TFile file(path.string().c_str(), "READ");
    auto* tree = file.Get<TTree>("Events");
    auto* branch = tree ? tree->GetBranch("PaEvent") : nullptr;
    const std::string expected_class = settings.payload_values ? "R4DCompassWideEvent" : "R4DCompassEvent";
    if (file.IsZombie() || !tree || tree->GetEntries() != settings.events || !branch ||
        expected_class != (branch->GetClassName() ? branch->GetClassName() : ""))
    {
        throw std::runtime_error("fixture verification failed: " + path.string());
    }
    if (settings.split_level > 1 && !HasBranchSuffix(tree->GetListOfBranches(), "chi2tot"))
    {
        throw std::runtime_error("split fixture has no physical chi2tot branch: " + path.string());
    }
    if (settings.payload_values && settings.split_level > 1 && !HasBranchSuffix(tree->GetListOfBranches(), "auxPayload"))
    {
        throw std::runtime_error("wide split fixture has no physical auxPayload branch: " + path.string());
    }
}

void Generate(const fs::path& path, const Settings& settings, int64_t file_index)
{
    TFile file(path.string().c_str(), "CREATE", "Synthetic COMPASS semantic benchmark",
               static_cast<Int_t>(settings.compression));
    if (file.IsZombie()) throw std::runtime_error("cannot create " + path.string());

    TTree tree("Events", "Synthetic COMPASS-like nested object layout");
    tree.SetAutoFlush(settings.flush_entries);
    auto event = R4DCompassEvent{};
    auto wide_event = R4DCompassWideEvent{};
    auto* event_ptr = &event;
    auto* wide_event_ptr = &wide_event;
    auto* branch = settings.payload_values
                       ? tree.Branch("PaEvent", "R4DCompassWideEvent", &wide_event_ptr,
                                     static_cast<Int_t>(settings.initial_basket), static_cast<Int_t>(settings.split_level))
                       : tree.Branch("PaEvent", "R4DCompassEvent", &event_ptr,
                                     static_cast<Int_t>(settings.initial_basket), static_cast<Int_t>(settings.split_level));
    if (!branch) throw std::runtime_error("cannot create PaEvent branch");
    tree.SetBasketSize("*", static_cast<Int_t>(settings.initial_basket));

    std::mt19937_64 random(static_cast<uint64_t>(settings.seed + file_index));
    std::uniform_int_distribution<int64_t> track_count(settings.tracks_min, settings.tracks_max);
    std::uniform_real_distribution<float> value(0.0F, 1.0F);

    for (int64_t entry = 0; entry < settings.events; ++entry)
    {
        if (entry == settings.switch_entry)
        {
            tree.FlushBaskets();
            tree.SetBasketSize("*", static_cast<Int_t>(settings.large_basket));
            tree.SetAutoFlush(-settings.large_basket);
        }

        std::vector<R4DTrack>* tracks = nullptr;
        if (settings.payload_values)
        {
            wide_event.run = static_cast<Int_t>(297000 + file_index);
            wide_event.event = static_cast<Long64_t>(entry);
            wide_event.auxPayload.resize(static_cast<size_t>(settings.payload_values));
            for (auto& payload : wide_event.auxPayload) payload = value(random);
            tracks = &wide_event.vecTrack;
        }
        else
        {
            event.run = static_cast<Int_t>(297000 + file_index);
            event.event = static_cast<Long64_t>(entry);
            tracks = &event.vecTrack;
        }
        tracks->clear();
        tracks->resize(static_cast<size_t>(track_count(random)));

        for (size_t track_index = 0; track_index < tracks->size(); ++track_index)
        {
            auto& track = (*tracks)[track_index];
            track.id = static_cast<Int_t>(track_index);
            track.chi2tot = 5.0F + 20.0F * value(random);
            track.vecTPar.clear();
            track.vecTPar.resize(static_cast<size_t>(settings.tpars));
            for (auto& tpar : track.vecTPar)
            {
                for (size_t i = 0; i < 15; ++i) tpar.Cov[i] = value(random);
                for (size_t i = 0; i < 5; ++i) tpar.Par[i] = value(random);
            }
        }

        if (tree.Fill() <= 0) throw std::runtime_error("cannot fill " + path.string());
    }

    tree.Write();
    file.Close();
    Verify(path, settings);
}

} // namespace

int main(int argc, char** argv)
{
    try
    {
        const auto settings = Parse(argc, argv);
        fs::create_directories(settings.output);
        for (int64_t file_index = 0; file_index < settings.files; ++file_index)
        {
            const auto path = settings.output / ("compass_object_" + std::to_string(file_index) + ".root");
            if (fs::exists(path)) throw std::runtime_error("file already exists: " + path.string());
            Generate(path, settings, file_index);
            std::cout << path << '\n';
        }
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
