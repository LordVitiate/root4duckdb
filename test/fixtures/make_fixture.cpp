#include "TestEvent.hpp"

#include <cstdio>

#include "TFile.h"
#include "TDirectory.h"
#include "TTree.h"
#include "TClonesArray.h"
#include "TNamed.h"
#include "TObjString.h"

#include <array>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static void WriteFixture(const fs::path& path, Int_t run_base, const std::vector<std::vector<double>>& events,
                         Int_t split_level = 99, const char* tree_name = "Events")
{
    TFile file(path.string().c_str(), "RECREATE");
    if (file.IsZombie())
    {
        throw std::runtime_error("Cannot create fixture ROOT file: " + path.string());
    }

    if (std::string(tree_name) == "TestEvent" || std::string(tree_name) == "Ambiguous")
    {
        TTree other("Other", "Earlier tree containing the same C++ class");
        TestEvent other_event;
        auto* other_pointer = &other_event;
        other.Branch("TestEvent", "TestEvent", &other_pointer, 32000, 99);
        other_event.run = 999;
        other_event.vecHit.emplace_back(99.0);
        other.Fill();
        other.Write();
    }
    TTree tree(tree_name, "ROOT4DuckDB integration fixture");
    auto* event = new TestEvent();
    auto* branch = tree.Branch("TestEvent", "TestEvent", &event, 32000, split_level);
    if (!branch)
    {
        delete event;
        throw std::runtime_error("Cannot create TestEvent object branch");
    }
    branch->SetBasketSize(256);

    Int_t event_index = 0;
    for (const auto& values : events)
    {
        constexpr std::array<size_t, 4> cursor_sizes = {99, 100, 101, 4099};
        const size_t cursor_size = run_base == 600 ? cursor_sizes.at(static_cast<size_t>(event_index)) : 0;
        event->run = run_base + event_index;
        event->flags = static_cast<UChar_t>(event_index % 3);
        event->signed_code = static_cast<Char_t>(event_index - 1);
        event->big_signed = static_cast<Long64_t>(9007199254740993LL + event_index);
        event->big_unsigned = static_cast<ULong64_t>(9007199254741993ULL + static_cast<ULong64_t>(event_index));
        event->compressed_float = static_cast<Float_t>(1.25 + event_index);
        event->compressed_double = 100.125 + event_index;
        event->inherited = 9000 + event_index;
        event->point.x = 1000.0 + event_index;
        event->point.y = 2000.0 + event_index;
        event->custom.tag = 700 + event_index;
        event->custom.score = 3000.5 + event_index;
        event->vertex[0] = static_cast<Float_t>(event_index * 10.0 + 0.0);
        event->vertex[1] = static_cast<Float_t>(event_index * 10.0 + 1.0);
        event->vertex[2] = static_cast<Float_t>(event_index * 10.0 + 2.0);
        for (int row = 0; row < 2; ++row)
        {
            for (int col = 0; col < 3; ++col)
            {
                event->matrix[row][col] = static_cast<Float_t>(event_index * 10.0 + row * 3 + col);
            }
        }
        event->mapScore.clear();
        event->mapScore.emplace(static_cast<Double_t>(event_index) + 0.25, static_cast<Double_t>(event->run));
        event->mapScore.emplace(static_cast<Double_t>(event_index) + 0.75, static_cast<Double_t>(event->run) + 0.5);
        event->setCode = {event_index, event_index + 10};
        event->header = {static_cast<UInt_t>(event->run), static_cast<UInt_t>(event_index),
                         static_cast<UInt_t>(1000 + event_index)};
        if (cursor_size)
        {
            event->header.resize(cursor_size);
            for (size_t i = 0; i < cursor_size; ++i)
            {
                event->header[i] = static_cast<UInt_t>(i);
            }
        }
        event->nestedPairs = {{{static_cast<Double_t>(event_index) + 1.5, 100 + event_index},
                               {static_cast<Double_t>(event_index) + 2.5, 200 + event_index}},
                              {{static_cast<Double_t>(event_index) + 3.5, 300 + event_index}}};
        event->vecLayer.clear();
        event->vecLayer.resize(2);
        for (size_t layer_index = 0; layer_index < event->vecLayer.size(); ++layer_index)
        {
            auto& layer = event->vecLayer[layer_index];
            layer.layer_id = static_cast<Int_t>(layer_index);
            layer.groups.resize(layer_index + 1);
            for (size_t group_index = 0; group_index < layer.groups.size(); ++group_index)
            {
                auto& group = layer.groups[group_index];
                group.group_id = static_cast<Int_t>(group_index);
                group.hits.emplace_back(static_cast<Double_t>(event_index * 100 + layer_index * 10 + group_index));
                group.hits.back().refs = {static_cast<Short_t>(event_index + layer_index + group_index),
                                          static_cast<Short_t>(10 + event_index + layer_index + group_index)};
            }
        }
        ++event_index;
        event->vecHit.clear();
        size_t hit_index = 0;
        for (const double value : values)
        {
            event->vecHit.emplace_back(value);
            auto& hit = event->vecHit.back();
            hit.params.emplace_back();
            hit.params.back().Cov[0] = static_cast<Float_t>(value);
            hit.params.back().Cov[1] = static_cast<Float_t>(value + 1.0);
            hit.params.back().Cov[2] = static_cast<Float_t>(value + 2.0);
            hit.kind = (hit_index % 2) == 0 ? TestKind::PRIMARY : TestKind::SECONDARY;
            hit.exact_id = static_cast<Long64_t>(9007199254740993LL + static_cast<Long64_t>(hit_index));
            hit.exact_uid = static_cast<ULong64_t>(9007199254741993ULL + static_cast<ULong64_t>(hit_index));
            hit.compressed = static_cast<Float_t>(value);
            hit.compressed_wide = value + 0.125;
            if (value == value)
            {
                hit.weights = {static_cast<Float_t>(value + 0.25), static_cast<Float_t>(value + 0.75)};
                hit.labels = {static_cast<Int_t>(value), static_cast<Int_t>(value + 100.0)};
                if ((hit_index % 2) == 0)
                {
                    hit.refs = {static_cast<Short_t>(value), static_cast<Short_t>(value + 10.0)};
                }
                else
                {
                    hit.refs = {static_cast<Short_t>(value)};
                }
            }
            ++hit_index;
        }
        if (cursor_size)
        {
            event->vecHit.emplace_back(0.0);
            auto& weights = event->vecHit.back().weights;
            weights.resize(cursor_size);
            for (size_t i = 0; i < cursor_size; ++i)
            {
                weights[i] = static_cast<Float_t>(i);
            }
        }
        tree.Fill();
    }

    tree.Write();
    file.Close();
    delete event;
}

static void WriteCompressionSectionFixture(const fs::path& path)
{
    TFile file(path.string().c_str(), "RECREATE");
    if (file.IsZombie())
    {
        throw std::runtime_error("Cannot create compression-section fixture");
    }
    TTree tree("Events", "Multi-section serialized basket fixture");
    auto* event = new TestEvent();
    auto* branch = tree.Branch("TestEvent", "TestEvent", &event, 64 * 1024 * 1024, 0);
    if (!branch)
    {
        delete event;
        throw std::runtime_error("Cannot create compression-section branch");
    }
    branch->SetBasketSize(64 * 1024 * 1024);

    event->run = 900;
    event->header.resize(4300000);
    for (size_t i = 0; i < event->header.size(); ++i)
    {
        event->header[i] = static_cast<UInt_t>(i);
    }
    tree.Fill();

    event->run = 901;
    event->header = {7U, 8U, 9U};
    tree.Fill();

    tree.Write();
    file.Close();
    delete event;
}

static void WriteStringSelectionFixture(const fs::path& path)
{
    TFile file(path.string().c_str(), "RECREATE");
    if (file.IsZombie())
    {
        throw std::runtime_error("Cannot create string selection fixture");
    }
    TestSetup setup;
    auto* pointer = &setup;
    TTree tree("TestSetup", "Semantic string predicate fixture");
    if (!tree.Branch("TestSetup", "TestSetup", &pointer, 32000, 1))
    {
        throw std::runtime_error("Cannot create TestSetup branch");
    }
    const auto add = [&](const char* name, Int_t code)
    {
        auto& detector = setup.detectors.emplace_back();
        detector.name = name;
        detector.code = code;
    };
    add("A", 10);
    add("B", 20);
    add("C", 30);
    tree.Fill();
    setup.detectors.clear();
    tree.Fill();
    add("B", 40);
    add("A", 50);
    tree.Fill();
    tree.Write();
}

static void WritePhysicalSplitFixture(const fs::path& path)
{
    TFile file(path.string().c_str(), "RECREATE");
    if (file.IsZombie())
    {
        throw std::runtime_error("Cannot create physical split fixture");
    }
    TTree tree("spdsim", "Physical split object and fixed array");
    auto* event = new TestEvent();
    auto* tracks = new TestEvent();
    tree.Branch("MCEvent.", "TestEvent", &event, 32000, 99);
    tree.Branch("MCTracks", "TestEvent", &tracks, 32000, 99);
    event->run = 42;
    tracks->run = 7;
    tracks->vertex[0] = 1;
    tracks->vertex[1] = 2;
    tracks->vertex[2] = 3;
    tree.Fill();
    tree.Write();
    file.Close();
    delete event;
    delete tracks;
}

static void WritePrefetchFixture(const fs::path& path)
{
    TFile file(path.string().c_str(), "RECREATE");
    if (file.IsZombie())
    {
        throw std::runtime_error("Cannot create sparse prefetch fixture");
    }
    TTree tree("Prefetch", "Six distinct baskets");
    Int_t value = 0;
    auto* branch = tree.Branch("value", &value, "value/I");
    if (!branch)
    {
        throw std::runtime_error("Cannot create sparse prefetch branch");
    }
    tree.SetAutoFlush(0);
    for (int i = 0; i < 12; ++i)
    {
        value = i;
        tree.Fill();
        if (i % 2 == 1 && tree.FlushBaskets() < 0)
        {
            throw std::runtime_error("Cannot flush sparse prefetch basket");
        }
    }
    tree.Write();
    TestEvent event;
    auto* pointer = &event;
    TTree indexed("IndexedPrefetch", "Four three-entry object baskets");
    indexed.SetAutoFlush(0);
    if (!indexed.Branch("TestEvent", "TestEvent", &pointer, 32000, 1))
    {
        throw std::runtime_error("Cannot create indexed prefetch branch");
    }
    for (int i = 0; i < 12; ++i)
    {
        event.run = i;
        indexed.Fill();
        if (i % 3 == 2 && indexed.FlushBaskets() < 0)
        {
            throw std::runtime_error("Cannot flush indexed prefetch basket");
        }
    }
    indexed.Write();
}

static void WriteBrowserFixture(const fs::path& path)
{
    TFile file(path.string().c_str(), "RECREATE");
    if (file.IsZombie())
    {
        throw std::runtime_error("Cannot create browser fixture");
    }
    TTree tree("spdsim", "Physical branch browsing fixture");
    auto* particles = new TClonesArray("TNamed", 2);
    auto* tracks = new TClonesArray("TNamed", 2);
    auto* vertices = new TClonesArray("TObjString", 2);
    tree.Branch("MCParticles", &particles, 32000, 99);
    tree.Branch("MCTracks", &tracks, 32000, 99);
    tree.Branch("MCVertices", &vertices, 32000, 99);
    new ((*particles)[0]) TNamed("particle", "one");
    new ((*tracks)[0]) TNamed("track", "one");
    new ((*vertices)[0]) TObjString("vertex");
    tree.Fill();
    tree.Write();
    tree.Write();
    TTree auxiliary("auxiliary", "Second TTree");
    Int_t event_id = 42;
    auxiliary.Branch("event_id", &event_id);
    UInt_t run_number = 296939;
    auxiliary.Branch("EventInfoAuxDyn.runNumber", &run_number, "EventInfoAuxDyn.runNumber/i");
    auxiliary.Fill();
    auxiliary.Write();
    Char_t links[128] = {};
    Int_t key = 0;
    TTree refs("Refs", "Independently filled reference branches");
    auto* links_branch = refs.Branch("Links", links, "Links/C");
    auto* keys_branch = refs.Branch("Keys", &key, "Keys/I");
    for (const auto* value : {"/Rec", "/Trigger", "", "/Bhadron"})
    {
        std::snprintf(links, sizeof(links), "%s", value);
        links_branch->Fill();
        keys_branch->Fill();
        ++key;
    }
    auto* short_branch = refs.Branch("Short", &key, "Short/I");
    short_branch->Fill();
    if (refs.GetEntries() != 0 || links_branch->GetEntries() != 4)
    {
        throw std::runtime_error("Invalid branch-filled ROOT regression fixture");
    }
    refs.Write();
    TTree strings("Strings", "Ordinary ROOT strings");
    strings.Branch("Text", links, "Text/C");
    std::snprintf(links, sizeof(links), "%s", "normal");
    strings.Fill();
    strings.Write();
    Char_t bytes[3] = {1, 2, 3};
    TTree fixed_chars("FixedChars", "Numeric char array");
    fixed_chars.Branch("Bytes", bytes, "Bytes[3]/B");
    fixed_chars.Fill();
    fixed_chars.Write();
    auto* directory = file.mkdir("nested");
    if (!directory)
    {
        throw std::runtime_error("Cannot create nested ROOT directory");
    }
    directory->cd();
    TTree decay("DecayTree", "Nested physical TTree fixture");
    Float_t b0_pt = 12.5F;
    decay.Branch("B0_PT", &b0_pt, "B0_PT/F");
    decay.Fill();
    decay.Write();
    file.cd();
    file.Close();
    delete particles;
    delete tracks;
    delete vertices;
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::cerr << "usage: make_fixture <output-directory>\n";
        return 2;
    }
    try
    {
        const fs::path output(argv[1]);
        fs::create_directories(output);
        WriteFixture(output / "a.root", 100, {{5.0, 12.0, 7.0, 18.0}, {}, {11.0}});
        WriteFixture(output / "b.root", 200, {{9.0, 20.0}, {10.0, 10.5}});
        WriteFixture(output / "c.root", 300, {{std::numeric_limits<double>::quiet_NaN(), 0.1}});
        WriteFixture(output / "packed.root", 400, {{1.0, 2.0}, {3.0}}, 0);
        // split_level=1 keeps TestHit fields inside the persistent vecHit ancestor
        // branch. This reproduces Phast layouts where no physical leaf exists for u/uv.
        WriteFixture(output / "ancestor.root", 500, {{1.0, 2.0}, {3.0}}, 1);
        // Exercise 99/100/101-element boundaries and multi-DataChunk cursor resume.
        WriteFixture(output / "cursor.root", 600, {{}, {}, {}, {}}, 1);
        // One 4099-element unsplit persistent member exercises real serialized
        // page resume across two complete DuckDB chunks and a three-value tail.
        std::vector<double> page_values(4099);
        for (size_t i = 0; i < page_values.size(); ++i)
        {
            page_values[i] = static_cast<double>(i);
        }
        WriteFixture(output / "serialized_page.root", 700, {page_values}, 1);
        WriteBrowserFixture(output / "browser.root");
        WriteStringSelectionFixture(output / "string_selection.root");
        WritePrefetchFixture(output / "prefetch.root");
        WritePhysicalSplitFixture(output / "physical_split.root");
        WriteCompressionSectionFixture(output / "compression_sections.root");
        WriteFixture(output / "class_collision.root", 800, {{1.0, 2.0, 3.0}}, 99, "TestEvent");
        WriteFixture(output / "class_ambiguous.root", 800, {{1.0, 2.0, 3.0}}, 99, "Ambiguous");
        WriteFixture(output / "class_collision_paged.root", 700, {page_values}, 1, "TestEvent");
    }
    catch (const std::exception& ex)
    {
        std::cerr << ex.what() << '\n';
        return 1;
    }
    return 0;
}
