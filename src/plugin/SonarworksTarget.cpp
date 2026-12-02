#include "SonarworksTarget.h"
#include "CorrectionCurves.h"

namespace {
// MixPhones' "Sonarworks Target", smoothed to 1/6 octave, in tenths of a dB
// (0 at 1 kHz), at these frequencies (the library's GraphicEQ frequencies).
const int kFreqs[] = { 20,21,22,23,24,26,27,29,30,32,34,36,38,40,43,45,48,50,53,56,59,63,66,70,74,78,83,87,92,97,103,109,115,121,128,136,143,151,160,169,178,188,199,210,222,235,248,262,277,292,309,326,345,364,385,406,429,453,479,506,534,565,596,630,665,703,743,784,829,875,924,977,1032,1090,1151,1216,1284,1357,1433,1514,1599,1689,1784,1885,1991,2103,2221,2347,2479,2618,2766,2921,3086,3260,3443,3637,3842,4058,4287,4528,4783,5052,5337,5637,5955,6290,6644,7018,7414,7831,8272,8738,9230,9749,10298,10878,11490,12137,12821,13543,14305,15110,15961,16860,17809,18812,19871 };
const int kTenths[] = { 48,48,48,48,48,49,49,50,50,50,49,48,46,44,38,34,25,19,12,8,6,6,5,3,1,-1,-2,-3,-4,-5,-5,-5,-6,-6,-6,-6,-6,-6,-6,-6,-6,-7,-8,-8,-9,-10,-10,-9,-9,-9,-8,-8,-8,-8,-8,-7,-6,-5,-4,-3,-2,-2,-2,-1,1,2,2,-1,-2,-2,-1,-1,1,4,8,14,19,25,31,38,44,51,58,66,74,82,88,95,104,111,115,115,110,104,101,100,100,98,92,83,74,70,71,69,58,41,29,24,24,24,7,-28,-60,-68,-54,-41,-36,-24,-13,-17,-32,-46,-54,-70,-95,-113,-117 };
static_assert(sizeof(kFreqs) == sizeof(kTenths));
} // namespace

std::vector<double> SonarworksTarget::targetAt(const std::vector<double>& freqs) {
    constexpr size_t n = sizeof(kFreqs) / sizeof(kFreqs[0]);
    std::vector<double> out;
    for (double f : freqs) {
        size_t j = 1;
        while (j < n - 1 && kFreqs[j] < f) ++j;
        const double f0 = kFreqs[j - 1], f1 = kFreqs[j];
        const double t = juce::jlimit(0.0, 1.0, std::log(f / f0) / std::log(f1 / f0));
        out.push_back((kTenths[j - 1] + t * (kTenths[j] - kTenths[j - 1])) / 10.0);
    }
    const double ref = bteq::curves::atOneKilohertz(freqs, out);
    for (auto& v : out) v -= ref;
    return out;
}

std::vector<const bteq::HeadphoneProfile*> SonarworksTarget::cachedProfilesFor(const std::string& headphone) const {
    std::vector<const bteq::HeadphoneProfile*> out;
    if (const auto it = built.find(headphone); it != built.end())
        for (const auto& p : it->second) out.push_back(&p);
    return out;
}

std::vector<const bteq::HeadphoneProfile*> SonarworksTarget::profilesFor(const std::string& headphone, const bteq::CurveLibrary& curves,
                                                                         const std::vector<double>& freqs) {
    if (cached(headphone)) return cachedProfilesFor(headphone);
    auto& list = built[headphone];
    // oratory1990's measurement when there is one (the target is on his rig), else the library's first.
    const std::vector<float>* measured = nullptr;
    juce::String measuredFrom;
    const auto all = curves.measurementsOf(headphone);
    for (const auto& m : all)
        if (m.source == "oratory1990" && m.curve->size() == freqs.size()) { measured = m.curve; measuredFrom = m.source; break; }
    if (measured == nullptr && !all.empty() && all.front().curve->size() == freqs.size()) {
        measured = all.front().curve;
        measuredFrom = juce::String(all.front().source) + (all.front().rig.empty() ? "" : " (" + juce::String(all.front().rig) + ")");
    }
    if (measured == nullptr || freqs.empty()) return {};
    const auto target = targetAt(freqs);
    std::vector<double> diff(freqs.size());
    for (size_t i = 0; i < diff.size(); ++i) diff[i] = target[i] - (double)(*measured)[i];
    const double ref = bteq::curves::atOneKilohertz(freqs, diff);
    for (auto& v : diff) v -= ref;
    bteq::HeadphoneProfile p;
    p.name = headphone;
    p.source = kSource;
    p.target = kTarget;
    p.graphicTenths = bteq::curves::toTenths(bteq::curves::smoothCorrection(freqs, diff));
    list.push_back(std::move(p));
    DearVrTargets::Curves c;
    c.measured.assign(measured->begin(), measured->end());
    for (double v : target) c.target.push_back((float)v);
    c.measuredFrom = measuredFrom;
    curveInfo[&list.back()] = std::move(c);
    return cachedProfilesFor(headphone);
}

const DearVrTargets::Curves* SonarworksTarget::curvesFor(const bteq::HeadphoneProfile* p) const {
    const auto it = curveInfo.find(p);
    return it == curveInfo.end() ? nullptr : &it->second;
}
