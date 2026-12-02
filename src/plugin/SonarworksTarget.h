#pragma once

#include <list>
#include <map>
#include "DearVrTargets.h"

// The Sonarworks target, as MixPhones (graph.mixphones.net) publishes it. Their
// headphone graphs use oratory1990's measurements (520 of their 521 match BEQ's
// copies of his data to about 1 dB), so the target already sits on his rig and
// is used as it is, with no conversion. For any headphone BEQ builds the curve
// from its measurement (oratory1990's when there is one) to this target, the
// way the S target does.
class SonarworksTarget {
public:
    static inline const std::string kSource = "Sonarworks", kTarget = "Sonarworks";
    static bool isSonarworks(const bteq::HeadphoneProfile* p) { return p != nullptr && p->source == kSource; }

    // The target on `freqs` (the library's GraphicEQ frequencies), 0 dB at 1 kHz.
    static std::vector<double> targetAt(const std::vector<double>& freqs);

    // The Sonarworks profile for a headphone (empty without a measurement). Pointers stay valid.
    std::vector<const bteq::HeadphoneProfile*> profilesFor(const std::string& headphone, const bteq::CurveLibrary& curves,
                                                           const std::vector<double>& freqs);
    bool cached(const std::string& headphone) const { return built.count(headphone) > 0; }
    std::vector<const bteq::HeadphoneProfile*> cachedProfilesFor(const std::string& headphone) const;
    const DearVrTargets::Curves* curvesFor(const bteq::HeadphoneProfile* p) const;

private:
    std::map<std::string, std::list<bteq::HeadphoneProfile>> built;
    std::map<const bteq::HeadphoneProfile*, DearVrTargets::Curves> curveInfo;
};
