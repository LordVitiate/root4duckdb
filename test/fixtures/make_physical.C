#include "TClonesArray.h"
#include "TFile.h"
#include "TNamed.h"
#include "TTree.h"
#include "TVector3.h"

#include <initializer_list>
#include <vector>

void make_physical(const char* output, int extra_entries = 0)
{
    TFile file(output, "RECREATE");
    TTree tree("spdsim", "Split collection regression");
    auto* tracks = new TClonesArray("TNamed", 4);
    auto* particles = new TClonesArray("TNamed", 4);
    auto* event = new TVector3(7, 0, 0);
    tree.Branch("MCTracks", &tracks, 32000, 99);
    tree.Branch("MCParticles", &particles, 32000, 99);
    tree.Branch("MCEvent.", "TVector3", &event, 32000, 99);
    Double_t event_x = 0;
    tree.Branch("event_x", &event_x, "event_x/D");
    const auto fill = [&]()
    {
        event_x = event->X();
        tree.Fill();
    };
    new ((*tracks)[0]) TNamed("track-0", "");
    new ((*tracks)[1]) TNamed("track-1", "");
    new ((*particles)[0]) TNamed("particle", "");
    tracks->At(0)->SetUniqueID(101);
    tracks->At(1)->SetUniqueID(102);
    particles->At(0)->SetUniqueID(999);
    fill();
    tracks->Clear("C");
    particles->Clear("C");
    event->SetX(8);
    fill();
    new ((*tracks)[0]) TNamed("track-2", "");
    new ((*particles)[0]) TNamed("particle-2", "");
    tracks->At(0)->SetUniqueID(103);
    particles->At(0)->SetUniqueID(888);
    event->SetX(9);
    fill();
    for (int i = 0; i < extra_entries; ++i)
    {
        tracks->Clear("C");
        particles->Clear("C");
        event->SetX(10 + i);
        fill();
    }
    tree.Write();
    TTree same_name("TVector3", "Class and tree name collision");
    auto* named = new TVector3(3, 4, 5);
    same_name.Branch("TVector3", "TVector3", &named, 32000, 99);
    same_name.Fill();
    same_name.Write();
    TTree fixed("fixed", "Fixed array leaf with a dimensioned branch name");
    Int_t values[4] = {};
    fixed.Branch("fNHits[4]", values, "fNHits[4]/I");
    for (int entry = 0; entry < 3; ++entry)
    {
        for (int element = 0; element < 4; ++element)
        {
            values[element] = 4 * entry + element + 1;
        }
        fixed.Fill();
    }
    fixed.Write();
    TTree variable("Events", "Counted primitive leaf regression");
    UInt_t nMuon = 0;
    Float_t pt[4] = {};
    Int_t charge[4] = {};
    variable.Branch("nMuon", &nMuon, "nMuon/i");
    variable.Branch("Muon_pt", pt, "Muon_pt[nMuon]/F");
    variable.Branch("Muon_charge", charge, "Muon_charge[nMuon]/I");
    for (const auto count : {0U, 2U, 1U, 0U, 3U})
    {
        nMuon = count;
        for (UInt_t i = 0; i < count; ++i)
        {
            pt[i] = static_cast<Float_t>(10 * variable.GetEntries() + i);
            charge[i] = i % 2 == 0 ? 1 : -1;
        }
        variable.Fill();
    }
    variable.Write();
    TTree vectors("Vectors", "Standalone primitive STL branches");
    std::vector<float> momentum;
    std::vector<ULong64_t> identity;
    vectors.Branch("Particles.pt", &momentum, 32000, 0);
    vectors.Branch("Particles.key", &identity, 32000, 0);
    for (const auto count : {0U, 2U, 1U, 0U, 3U})
    {
        momentum.clear();
        identity.clear();
        for (UInt_t i = 0; i < count; ++i)
        {
            momentum.push_back(static_cast<float>(10 * vectors.GetEntries() + i));
            identity.push_back(9007199254740993ULL + static_cast<ULong64_t>(10 * vectors.GetEntries() + i));
        }
        vectors.Fill();
    }
    vectors.Write();
    file.Close();
    delete named;
    delete event;
    delete tracks;
    delete particles;
}
