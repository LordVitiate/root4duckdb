#pragma once

#include <utility>
#include <vector>

class DataObject
{
  public:
    virtual ~DataObject() = default;
    unsigned char pad0[8]; //!
    unsigned char m_version = 0;
    unsigned char pad1[23]; //!
};

namespace LHCb
{

struct PackedParticle
{
    long long key;
    int particleID, measMass, measMassErr, lv_px, lv_py, lv_pz;
    float lv_mass;
    int refx, refy, refz;
    int momCov00, momCov11, momCov22, momCov33;
    short momCov10, momCov20, momCov21, momCov30, momCov31, momCov32;
    int posCov00, posCov11, posCov22;
    short posCov10, posCov20, posCov21;
    int pmCov00, pmCov01, pmCov02, pmCov10, pmCov11, pmCov12;
    int pmCov20, pmCov21, pmCov22, pmCov30, pmCov31, pmCov32;
    unsigned int firstExtra, lastExtra;
    long long vertex, proto;
    unsigned int firstDaughter, lastDaughter;
};

class PackedParticles : public DataObject
{
  public:
    char m_packingVersion = 1;
    std::vector<PackedParticle> m_vect;
    std::vector<std::pair<int, int>> m_extra;
    std::vector<long long> m_daughters;
};

} // namespace LHCb

static_assert(sizeof(DataObject) == 40);
static_assert(sizeof(LHCb::PackedParticle) == 176);
static_assert(sizeof(LHCb::PackedParticles) == 120);
