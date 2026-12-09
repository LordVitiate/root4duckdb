#ifndef ROOT4DUCKDB_BENCH_BENCH_EVENT_HPP
#define ROOT4DUCKDB_BENCH_BENCH_EVENT_HPP

#include "Rtypes.h"
#include "TObject.h"

#include <vector>

class R4DTPar
{
  public:
    Float_t Cov[15] = {};
    Float_t Par[5] = {};
    ClassDef(R4DTPar, 1);
};

class R4DTrack
{
  public:
    Int_t id = 0;
    Float_t chi2tot = 0.0F;
    std::vector<R4DTPar> vecTPar;
    ClassDef(R4DTrack, 1);
};

class R4DCompassEvent : public TObject
{
  public:
    Int_t run = 0;
    Long64_t event = 0;
    std::vector<R4DTrack> vecTrack;
    ClassDefOverride(R4DCompassEvent, 1);
};

class R4DCompassWideEvent : public TObject
{
  public:
    Int_t run = 0;
    Long64_t event = 0;
    std::vector<Float_t> auxPayload;
    std::vector<R4DTrack> vecTrack;
    ClassDefOverride(R4DCompassWideEvent, 1);
};

class R4DPhysicalTrack : public TObject
{
  public:
    Int_t id = 0;
    Float_t chi2tot = 0.0F;
    Float_t Cov[15] = {};
    ClassDefOverride(R4DPhysicalTrack, 1);
};

#endif
