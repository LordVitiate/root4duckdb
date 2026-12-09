#include "BenchEvent.hpp"

#include "TBranch.h"
#include "TClonesArray.h"
#include "TFile.h"
#include "TNamed.h"
#include "TParticle.h"
#include "TTree.h"
#include "TVector3.h"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>
#include <unistd.h>

namespace fs = std::filesystem;

namespace
{

struct Settings
{
    fs::path output = fs::path("/tmp") / ("root4duckdb-bench-" + std::to_string(getuid()));
    std::string profile = "both";
    int64_t events = 1000;
    int64_t files = 1;
    int64_t tracks = 16;
    int64_t initial_basket = 32000;
    int64_t large_basket = 25600000;
    int64_t switch_entry = 8190;
    int64_t flush_entries = 8190;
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
    Settings options;
    for (int i = 1; i < argc; i += 2)
    {
        const std::string flag(argv[i]);
        if (flag == "--help")
        {
            std::cout << "--out DIR --profile compass|spd|both --events N --files N --tracks N "
                         "--initial-basket BYTES --large-basket BYTES "
                         "--switch-entry N --flush-entries N --compression 0..9 --seed N\n";
            std::exit(0);
        }
        if (i + 1 >= argc)
        {
            throw std::invalid_argument("missing value for " + flag);
        }
        const std::string value(argv[i + 1]);
        if (flag == "--out") options.output = value;
        else if (flag == "--profile") options.profile = value;
        else if (flag == "--events") options.events = Number(value, 1, 100000000);
        else if (flag == "--files") options.files = Number(value, 1, 10000);
        else if (flag == "--tracks") options.tracks = Number(value, 1, 100000);
        else if (flag == "--initial-basket") options.initial_basket = Number(value, 1024, 100000000);
        else if (flag == "--large-basket") options.large_basket = Number(value, 1024, 100000000);
        else if (flag == "--switch-entry") options.switch_entry = Number(value, 0, 100000000);
        else if (flag == "--flush-entries") options.flush_entries = Number(value, 1, 100000000);
        else if (flag == "--compression") options.compression = Number(value, 0, 9);
        else if (flag == "--seed") options.seed = Number(value, 0, 2147483647);
        else throw std::invalid_argument("unknown argument: " + flag);
    }
    if (options.profile != "compass" && options.profile != "spd" && options.profile != "both")
    {
        throw std::invalid_argument("profile must be compass, spd or both");
    }
    return options;
}

TBranch* RequireBranch(TBranch* branch)
{
    if (!branch)
    {
        throw std::runtime_error("cannot create ROOT tree branch");
    }
    return branch;
}

void ConfigureBaskets(TTree& tree, const Settings& settings)
{
    tree.SetAutoFlush(settings.flush_entries);
    tree.SetBasketSize("*", static_cast<Int_t>(settings.initial_basket));
}

void SwitchBaskets(TTree& tree, const Settings& settings, int64_t entry)
{
    if (entry != settings.switch_entry) return;
    tree.FlushBaskets();
    tree.SetBasketSize("*", static_cast<Int_t>(settings.large_basket));
    tree.SetAutoFlush(-settings.large_basket);
}

void VerifyFile(const fs::path& path, const std::string& tree_name, int64_t expected,
                const std::vector<std::string>& expected_branches)
{
    TFile file(path.string().c_str(), "READ");
    auto* tree = file.Get<TTree>(tree_name.c_str());
    if (file.IsZombie() || !tree || tree->GetEntries() != expected)
    {
        throw std::runtime_error("ROOT fixture verification failed: " + path.string());
    }
    for (const auto& name : expected_branches)
    {
        if (!tree->GetBranch(name.c_str())) throw std::runtime_error("missing branch " + name + " in " + path.string());
    }
}

void CompassFile(const fs::path& path, const Settings& settings, int64_t file_index)
{
    TFile file(path.string().c_str(), "CREATE", "Synthetic COMPASS-like ROOT benchmark",
               static_cast<Int_t>(settings.compression));
    if (file.IsZombie()) throw std::runtime_error("cannot create " + path.string());

    TTree tree("PaEvent", "Synthetic COMPASS-like split track layout");
    Int_t run = static_cast<Int_t>(297000 + file_index);
    Long64_t entry_id = 0;
    TClonesArray tracks("R4DPhysicalTrack", static_cast<Int_t>(settings.tracks));
    auto* tracks_ptr = &tracks;
    RequireBranch(tree.Branch("run", &run, "run/I"));
    RequireBranch(tree.Branch("entry_id", &entry_id, "entry_id/L"));
    RequireBranch(tree.Branch("vecTrack", &tracks_ptr));
    ConfigureBaskets(tree, settings);

    std::mt19937_64 random(static_cast<uint64_t>(settings.seed + file_index));
    std::uniform_real_distribution<float> uniform(0.0F, 1.0F);
    for (int64_t event = 0; event < settings.events; ++event)
    {
        SwitchBaskets(tree, settings, event);
        entry_id = static_cast<Long64_t>(event);
        tracks.Clear("C");
        for (int64_t track_index = 0; track_index < settings.tracks; ++track_index)
        {
            auto* track = new (tracks[static_cast<Int_t>(track_index)]) R4DPhysicalTrack();
            track->id = static_cast<Int_t>(track_index);
            track->chi2tot = 5.0F + 20.0F * uniform(random);
            for (auto& value : track->Cov) value = uniform(random);
        }
        if (tree.Fill() <= 0) throw std::runtime_error("cannot fill " + path.string());
    }

    tree.Write();
    file.Close();
    VerifyFile(path, "PaEvent", settings.events, {"vecTrack", "vecTrack.chi2tot"});
}

void SpdFile(const fs::path& path, const Settings& settings, int64_t file_index)
{
    TFile file(path.string().c_str(), "CREATE", "Synthetic SPD-like ROOT benchmark", static_cast<Int_t>(settings.compression));
    if (file.IsZombie()) throw std::runtime_error("cannot create " + path.string());
    TTree tree("spdsim", "Synthetic SPD-like physical object branches");
    TNamed mc_event;
    auto* event_ptr = &mc_event;
    TClonesArray tracks("TParticle", static_cast<Int_t>(settings.tracks));
    TClonesArray particles("TParticle", static_cast<Int_t>(settings.tracks));
    TClonesArray vertices("TVector3", 1);
    auto* tracks_ptr = &tracks;
    auto* particles_ptr = &particles;
    auto* vertices_ptr = &vertices;
    RequireBranch(tree.Branch("MCEvent.", "TNamed", &event_ptr));
    RequireBranch(tree.Branch("MCTracks", &tracks_ptr));
    RequireBranch(tree.Branch("MCParticles", &particles_ptr));
    RequireBranch(tree.Branch("MCVertices", &vertices_ptr));
    ConfigureBaskets(tree, settings);
    std::mt19937_64 random(static_cast<uint64_t>(settings.seed + file_index));
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    for (int64_t event = 0; event < settings.events; ++event)
    {
        SwitchBaskets(tree, settings, event);
        mc_event.SetName(std::to_string(event).c_str());
        mc_event.SetTitle("synthetic_spd_event");
        tracks.Clear("C");
        particles.Clear("C");
        vertices.Clear("C");
        new (vertices[0]) TVector3(uniform(random), uniform(random), uniform(random));
        for (int64_t track = 0; track < settings.tracks; ++track)
        {
            const double px = uniform(random), py = uniform(random), pz = 1.0 + uniform(random);
            const double energy = std::sqrt(px * px + py * py + pz * pz + 0.01948);
            new (tracks[static_cast<Int_t>(track)]) TParticle(211, 1, -1, -1, -1, -1, px, py, pz, energy, 0, 0, 0, 0);
            new (particles[static_cast<Int_t>(track)]) TParticle(211, 1, -1, -1, -1, -1, px, py, pz, energy, 0, 0, 0, 0);
        }
        if (tree.Fill() <= 0) throw std::runtime_error("cannot fill " + path.string());
    }
    tree.Write();
    file.Close();
    VerifyFile(path, "spdsim", settings.events, {"MCEvent.", "MCTracks", "MCParticles", "MCVertices"});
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
            const std::string number = std::to_string(file_index);
            if (settings.profile == "compass" || settings.profile == "both")
            {
                const auto path = settings.output / ("compass_" + number + ".root");
                if (fs::exists(path)) throw std::runtime_error("file already exists: " + path.string());
                CompassFile(path, settings, file_index);
                std::cout << path << '\n';
            }
            if (settings.profile == "spd" || settings.profile == "both")
            {
                const auto path = settings.output / ("spd_" + number + ".root");
                if (fs::exists(path)) throw std::runtime_error("file already exists: " + path.string());
                SpdFile(path, settings, file_index);
                std::cout << path << '\n';
            }
        }
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
