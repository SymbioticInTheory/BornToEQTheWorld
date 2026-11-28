#include "DearVrTargets.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
// Where dearVR MIX keeps its data (the same file on Windows and macOS).
juce::Array<juce::File> installedLocations() {
    juce::Array<juce::File> out;
    const auto common = juce::File::getSpecialLocation(juce::File::commonApplicationDataDirectory);
    for (const char* vendor : { "DearReality", "Dear Reality" })
        for (const char* product : { "dearVRMix", "dearVR MIX" })
            out.add(common.getChildFile(vendor).getChildFile(product).getChildFile("hpc.dat"));
    out.add(juce::File("/Library/Application Support/DearReality/dearVRMix/hpc.dat"));
    return out;
}

double atOneKilohertz(const std::vector<double>& freqs, const std::vector<double>& db) {
    double sum = 0;
    int n = 0;
    for (size_t i = 0; i < freqs.size(); ++i)
        if (freqs[i] >= 800 && freqs[i] <= 1250) { sum += db[i]; ++n; }
    return n > 0 ? sum / n : 0.0;
}

// The same smoothing "Sound like another headphone" uses: about 1/6, 1/3 and
// 2/3 octave below 2 kHz, 2-6 kHz and above; limited to -18..+12 dB and faded
// out above 12 kHz, where measurements are least repeatable.
std::vector<double> smoothCorrection(const std::vector<double>& freqs, const std::vector<double>& diff) {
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
std::vector<int16_t> toTenths(const std::vector<double>& db) {
    const double peak = std::max(0.0, *std::max_element(db.begin(), db.end()));
    std::vector<int16_t> out;
    for (double v : db) out.push_back((int16_t)juce::jlimit(-32000, 32000, juce::roundToInt((v - peak) * 10.0)));
    return out;
}

// Magnitude of a filter on the library's frequencies: dB averaged over the
// log-frequency band around each point, 0 dB at 1 kHz.
std::vector<double> magnitudeAt(const std::vector<float>& ir, double rate, const std::vector<double>& freqs) {
    constexpr int order = 16, size = 1 << order;
    std::vector<float> buf((size_t)size * 2, 0.0f);
    std::copy_n(ir.begin(), std::min(ir.size(), (size_t)size), buf.begin());
    juce::dsp::FFT fft(order);
    fft.performFrequencyOnlyForwardTransform(buf.data(), true);
    std::vector<double> db((size_t)size / 2 + 1);
    for (size_t k = 0; k < db.size(); ++k) db[k] = 20.0 * std::log10((double)buf[k] + 1e-12);
    const double binHz = rate / size;
    std::vector<double> out(freqs.size());
    for (size_t i = 0; i < freqs.size(); ++i) {
        const double lo = i == 0 ? freqs[0] * freqs[0] / std::sqrt(freqs[0] * freqs[1]) : std::sqrt(freqs[i - 1] * freqs[i]);
        const double hi = i + 1 == freqs.size() ? freqs[i] * freqs[i] / std::sqrt(freqs[i - 1] * freqs[i]) : std::sqrt(freqs[i] * freqs[i + 1]);
        double sum = 0;
        int n = 0;
        for (size_t k = (size_t)std::ceil(lo / binHz); k < db.size() && (double)k * binHz < hi; ++k) { sum += db[k]; ++n; }
        out[i] = n > 0 ? sum / n : db[std::min(db.size() - 1, (size_t)std::lround(freqs[i] / binHz))];
    }
    const double ref = atOneKilohertz(freqs, out);
    for (auto& v : out) v -= ref;
    return out;
}

bool startsWithWord(const std::string& s, const std::string& prefix) {
    // "akgk701sampleb" starts with "akgk701", but "sennheiserhd250" doesn't start with "sennheiserhd25".
    return prefix.size() >= 5 && s.size() > prefix.size() && s.compare(0, prefix.size(), prefix) == 0
        && !std::isdigit((unsigned char)s[prefix.size()]);
}
} // namespace

std::string DearVrTargets::searchKey(const std::string& s) {
    std::string out;
    for (char c : s)
        if (std::isalnum((unsigned char)c)) out += (char)std::tolower((unsigned char)c);
    return out;
}

juce::File DearVrTargets::savedCopy() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Born To EQ The World").getChildFile("dearVR").getChildFile("hpc.dat");
}

// hpc.dat is a FlatBuffers file: a root table holding a list of models, each
// with a name and filter sets (linear phase and minimum phase), each with one
// filter per sample rate. Every read is bounds-checked; anything unexpected
// gives an empty list.
std::vector<DearVrTargets::Model> DearVrTargets::parse(const juce::MemoryBlock& data) {
    const auto* d = static_cast<const uint8_t*>(data.getData());
    const size_t size = data.getSize();
    struct Bad {};
    auto u32 = [&](size_t o) -> uint32_t {
        if (o + 4 > size) throw Bad {};
        return (uint32_t)d[o] | (uint32_t)d[o + 1] << 8 | (uint32_t)d[o + 2] << 16 | (uint32_t)d[o + 3] << 24;
    };
    auto u16 = [&](size_t o) -> uint16_t {
        if (o + 2 > size) throw Bad {};
        return (uint16_t)(d[o] | d[o + 1] << 8);
    };
    auto field = [&](size_t table, int index) -> size_t { // offset of a field, 0 if absent
        const size_t vt = (size_t)((int64_t)table - (int32_t)u32(table));
        const int count = (u16(vt) - 4) / 2;
        if (index >= count) return 0;
        const uint16_t off = u16(vt + 4 + 2 * (size_t)index);
        return off == 0 ? 0 : table + off;
    };
    auto ref = [&](size_t at) { return at + u32(at); };
    auto vec = [&](size_t at) {
        const size_t v = ref(at);
        std::vector<size_t> out;
        const uint32_t n = u32(v);
        if (n > 100000) throw Bad {};
        for (uint32_t i = 0; i < n; ++i) out.push_back(ref(v + 4 + 4 * i));
        return out;
    };

    std::vector<Model> models;
    try {
        if (size < 8 || std::memcmp(d + 4, "HPIR", 4) != 0) return {};
        const size_t root = u32(0);
        const size_t list = field(root, 1);
        if (list == 0) return {};
        for (const size_t entry : vec(list)) {
            const size_t nameField = field(entry, 1), setsField = field(entry, 2);
            if (nameField == 0 || setsField == 0) continue;
            const size_t str = ref(nameField);
            const uint32_t len = u32(str);
            if (str + 4 + len > size || len > 200) continue;
            Model m;
            m.name.assign(reinterpret_cast<const char*>(d + str + 4), len);
            m.key = searchKey(m.name);
            // The minimum-phase set is the one without a latency field; take its 48 kHz filter.
            for (const size_t set : vec(setsField)) {
                if (field(set, 0) != 0 || field(set, 1) == 0) continue;
                for (const size_t r : vec(field(set, 1))) {
                    const size_t rateField = field(r, 0), chans = field(r, 1);
                    if (rateField == 0 || chans == 0 || u32(rateField) != 48000) continue;
                    const auto ch = vec(chans);
                    if (ch.empty() || field(ch[0], 0) == 0) continue;
                    const size_t fv = ref(field(ch[0], 0));
                    const uint32_t n = u32(fv);
                    if (n == 0 || n > 1000000 || fv + 4 + (size_t)n * 4 > size) continue;
                    m.ir.resize(n);
                    std::memcpy(m.ir.data(), d + fv + 4, (size_t)n * 4);
                }
            }
            if (!m.ir.empty()) models.push_back(std::move(m));
        }
    } catch (const Bad&) {
        return {};
    }
    return models;
}

bool DearVrTargets::load(const std::vector<double>& libraryFreqs) {
    if (tried || libraryFreqs.size() < 2) return available();
    tried = true;
    // BEQ's own copy first; otherwise dearVR's, copied the first time it is seen.
    auto file = savedCopy();
    if (!file.existsAsFile())
        for (const auto& f : installedLocations())
            if (f.existsAsFile()) {
                file.getParentDirectory().createDirectory();
                if (!f.copyFileTo(file)) file = f;
                break;
            }
    juce::MemoryBlock data;
    if (!file.existsAsFile() || !file.loadFileAsData(data)) return false;
    auto parsed = parse(data);
    freqs = libraryFreqs;
    for (auto& m : parsed) m.db = magnitudeAt(m.ir, 48000.0, freqs);
    models = std::move(parsed);
    return available();
}


void DearVrTargets::buildTarget(const bteq::CurveLibrary& curves) {
    if (targetBuilt) return;
    targetBuilt = true;
    // Which library headphone each model is: the same name, else the longest
    // library name it starts with, else the shortest that starts with it.
    std::vector<std::pair<std::string, std::string>> names; // key, name
    for (const auto& n : curves.measuredNames()) names.push_back({ searchKey(n), n });
    for (auto& m : models) {
        std::string best;
        size_t bestLen = 0;
        for (const auto& [k, n] : names)
            if (k == m.key) { best = n; break; }
        if (best.empty())
            for (const auto& [k, n] : names)
                if (k.size() >= 6 && k.size() > bestLen && m.key.compare(0, k.size(), k) == 0) { best = n; bestLen = k.size(); }
        if (best.empty()) {
            bestLen = SIZE_MAX;
            for (const auto& [k, n] : names)
                if (k.size() > m.key.size() && k.size() < bestLen && k.compare(0, m.key.size(), m.key) == 0) { best = n; bestLen = k.size(); }
        }
        m.libraryName = best;
    }
    // The reference each model's filter aims at, on oratory1990's measurements.
    std::vector<std::vector<double>> implied;
    for (const auto& m : models) {
        if (m.libraryName.empty()) continue;
        for (const auto& meas : curves.measurementsOf(m.libraryName)) {
            if (meas.source != "oratory1990" || meas.curve->size() != freqs.size()) continue;
            std::vector<double> t(freqs.size());
            for (size_t i = 0; i < t.size(); ++i) t[i] = (double)(*meas.curve)[i] + m.db[i];
            const double ref = atOneKilohertz(freqs, t);
            for (auto& v : t) v -= ref;
            implied.push_back(std::move(t));
            break;
        }
    }
    targetModels = (int)implied.size();
    if (implied.size() < 5) return;
    target.assign(freqs.size(), 0.0);
    for (size_t i = 0; i < freqs.size(); ++i) {
        std::vector<double> col;
        for (const auto& t : implied) col.push_back(t[i]);
        std::nth_element(col.begin(), col.begin() + (long)col.size() / 2, col.end());
        double med = col[col.size() / 2];
        if (col.size() % 2 == 0) {
            const double upper = med;
            std::nth_element(col.begin(), col.begin() + (long)col.size() / 2 - 1, col.end());
            med = 0.5 * (upper + col[col.size() / 2 - 1]);
        }
        target[i] = med;
    }
}

std::vector<const bteq::HeadphoneProfile*> DearVrTargets::cachedProfilesFor(const std::string& headphone) const {
    std::vector<const bteq::HeadphoneProfile*> out;
    if (const auto it = built.find(headphone); it != built.end())
        for (const auto& p : it->second) out.push_back(&p);
    return out;
}

std::vector<const bteq::HeadphoneProfile*> DearVrTargets::profilesFor(const std::string& headphone, const bteq::CurveLibrary& curves) {
    if (cached(headphone) || models.empty()) return cachedProfilesFor(headphone);
    buildTarget(curves);
    auto& list = built[headphone];
    auto make = [&](const std::string& targetName, const std::vector<double>& eq) -> bteq::HeadphoneProfile& {
        bteq::HeadphoneProfile p;
        p.name = headphone;
        p.source = kSource;
        p.target = targetName;
        p.graphicTenths = toTenths(eq);
        list.push_back(std::move(p));
        return list.back();
    };

    // This headphone's measurement: oratory1990's when there is one (the
    // target is on his rig), else the library's first.
    const std::vector<float>* measured = nullptr;
    juce::String measuredFrom;
    const auto all = curves.measurementsOf(headphone);
    for (const auto& m : all)
        if (m.source == "oratory1990" && m.curve->size() == freqs.size()) { measured = m.curve; measuredFrom = m.source; break; }
    if (measured == nullptr && !all.empty() && all.front().curve->size() == freqs.size()) {
        measured = all.front().curve;
        measuredFrom = juce::String(all.front().source) + (all.front().rig.empty() ? "" : " (" + juce::String(all.front().rig) + ")");
    }

    if (measured != nullptr && !target.empty()) {
        std::vector<double> diff(freqs.size());
        for (size_t i = 0; i < diff.size(); ++i) diff[i] = target[i] - (double)(*measured)[i];
        const double ref = atOneKilohertz(freqs, diff);
        for (auto& v : diff) v -= ref;
        const auto& p = make(kTarget, smoothCorrection(freqs, diff));
        Curves c;
        c.measured.assign(measured->begin(), measured->end());
        c.target.assign(target.begin(), target.end());
        c.measuredFrom = measuredFrom;
        curveInfo[&p] = std::move(c);
    }

    // dearVR's own filter for this model (or its variants, e.g. "(sample B)").
    const auto key = searchKey(headphone);
    std::vector<const Model*> own;
    for (const auto& m : models) {
        const auto libKey = searchKey(m.libraryName);
        if (key == m.key || key == libKey || startsWithWord(key, m.key) || startsWithWord(key, libKey)) own.push_back(&m);
    }
    for (const auto* m : own) {
        const auto& p = make(own.size() == 1 ? kExactTarget : "S target (exact, " + m->name + ")", m->db);
        Curves c;
        if (measured != nullptr) {
            c.measured.assign(measured->begin(), measured->end());
            std::vector<double> t(freqs.size());
            for (size_t i = 0; i < t.size(); ++i) t[i] = (double)(*measured)[i] + m->db[i];
            const double ref = atOneKilohertz(freqs, t);
            for (double v : t) c.target.push_back((float)(v - ref));
            c.measuredFrom = measuredFrom;
        }
        curveInfo[&p] = std::move(c);
    }
    return cachedProfilesFor(headphone);
}

const DearVrTargets::Curves* DearVrTargets::curvesFor(const bteq::HeadphoneProfile* p) const {
    const auto it = curveInfo.find(p);
    return it == curveInfo.end() || it->second.measured.empty() ? nullptr : &it->second;
}
