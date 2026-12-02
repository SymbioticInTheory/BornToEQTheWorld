#pragma once

// Shared by the targets BEQ works out itself (S target, Sonarworks): a curve from
// a headphone's measurement to a target, on the library's GraphicEQ frequencies.

#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace bteq::curves {

inline double atOneKilohertz(const std::vector<double>& freqs, const std::vector<double>& db) {
    double sum = 0;
    int n = 0;
    for (size_t i = 0; i < freqs.size(); ++i)
        if (freqs[i] >= 800 && freqs[i] <= 1250) { sum += db[i]; ++n; }
    return n > 0 ? sum / n : 0.0;
}

// The same smoothing "Sound like another headphone" uses: about 1/6, 1/3 and
// 2/3 octave below 2 kHz, 2-6 kHz and above; limited to -18..+12 dB and faded
// out above 12 kHz, where measurements are least repeatable.
inline std::vector<double> smoothCorrection(const std::vector<double>& freqs, const std::vector<double>& diff) {
    const size_t n = freqs.size();
    std::vector<double> out(n);
    for (size_t i = 0; i < n; ++i) {
        const int half = freqs[i] < 2000 ? 1 : freqs[i] < 6000 ? 2 : 4;
        double sum = 0;
        int count = 0;
        for (int j = (int)i - half; j <= (int)i + half; ++j)
            if (j >= 0 && j < (int)n) { sum += diff[(size_t)j]; ++count; }
        double v = juce::jlimit(-18.0, 12.0, sum / count);
        if (freqs[i] > 12000) v *= juce::jlimit(0.0, 1.0, std::log(20000.0 / freqs[i]) / std::log(20000.0 / 12000.0));
        out[i] = v;
    }
    return out;
}

// A GraphicEQ curve as BEQ keeps it: peak at 0 dB or below, tenths of a dB.
inline std::vector<int16_t> toTenths(const std::vector<double>& db) {
    const double peak = std::max(0.0, *std::max_element(db.begin(), db.end()));
    std::vector<int16_t> out;
    for (double v : db) out.push_back((int16_t)juce::jlimit(-32000, 32000, juce::roundToInt((v - peak) * 10.0)));
    return out;
}

} // namespace bteq::curves
