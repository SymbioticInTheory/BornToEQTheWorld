#include "BeqRoom.h"
#include "BinaryData.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <complex>
#include <map>

namespace BeqRoom {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kSpeedOfSound = 343.0;

// ---------------------------------------------------------------- small FFT
using Cx = std::complex<double>;

void fft(std::vector<Cx>& a, bool inverse) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = 2.0 * kPi / (double)len * (inverse ? 1.0 : -1.0);
        const Cx wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            Cx w(1.0);
            for (size_t j = 0; j < len / 2; ++j) {
                const Cx u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wl;
            }
        }
    }
    if (inverse)
        for (auto& x : a) x /= (double)n;
}

size_t nextPow2(size_t n) {
    size_t p = 1;
    while (p < n) p <<= 1;
    return p;
}

// Linear convolution of a and b by FFT.
std::vector<float> convolve(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.empty() || b.empty()) return {};
    const size_t out = a.size() + b.size() - 1, n = nextPow2(out);
    std::vector<Cx> fa(n), fb(n);
    for (size_t i = 0; i < a.size(); ++i) fa[i] = a[i];
    for (size_t i = 0; i < b.size(); ++i) fb[i] = b[i];
    fft(fa, false);
    fft(fb, false);
    for (size_t i = 0; i < n; ++i) fa[i] *= fb[i];
    fft(fa, true);
    std::vector<float> r(out);
    for (size_t i = 0; i < out; ++i) r[i] = (float)fa[i].real();
    return r;
}

// A minimum-phase filter with the magnitude dbAt(Hz), `taps` long, faded at the end.
std::vector<float> minimumPhase(const std::function<double(double)>& dbAt, double fs, int order, int taps) {
    const size_t n = (size_t)1 << order;
    std::vector<Cx> c(n);
    for (size_t k = 0; k <= n / 2; ++k) {
        const double hz = (double)k * fs / (double)n;
        const double logMag = dbAt(juce::jmax(hz, 1.0)) * std::log(10.0) / 20.0;
        c[k] = logMag;
        if (k > 0 && k < n / 2) c[n - k] = logMag;
    }
    fft(c, true); // real cepstrum
    for (size_t k = 1; k < n / 2; ++k) c[k] *= 2.0;
    for (size_t k = n / 2 + 1; k < n; ++k) c[k] = 0.0;
    fft(c, false);
    for (auto& x : c) x = std::exp(x);
    fft(c, true);
    taps = juce::jmin(taps, (int)n);
    std::vector<float> h((size_t)taps);
    const int fade = taps / 4;
    for (int i = 0; i < taps; ++i) {
        double w = 1.0;
        if (i >= taps - fade) w = 0.5 * (1.0 + std::cos(kPi * (double)(i - (taps - fade)) / (double)fade));
        h[(size_t)i] = (float)(c[(size_t)i].real() * w);
    }
    return h;
}

// Interpolates a dB curve given at ascending frequencies, on a log scale; holds the ends.
double interpolateDb(const std::vector<double>& f, const std::vector<double>& db, double hz) {
    if (f.empty()) return 0.0;
    if (hz <= f.front()) return db.front();
    if (hz >= f.back()) return db.back();
    const auto it = std::upper_bound(f.begin(), f.end(), hz);
    const size_t i = (size_t)(it - f.begin());
    const double t = std::log(hz / f[i - 1]) / std::log(f[i] / f[i - 1]);
    return db[i - 1] + (db[i] - db[i - 1]) * t;
}

// Band-limited resampling of a short response.
std::vector<float> resample(const std::vector<float>& x, double from, double to) {
    if (std::abs(from - to) < 0.5) return x;
    const double ratio = to / from, g = juce::jmin(1.0, ratio);
    constexpr double kHalf = 24.0;
    const double half = kHalf / g;
    const int m = (int)std::ceil((double)x.size() * ratio) + (int)std::ceil(kHalf);
    std::vector<float> y((size_t)m);
    for (int j = 0; j < m; ++j) {
        const double t = (double)j / ratio;
        const int k0 = juce::jmax(0, (int)std::ceil(t - half)), k1 = juce::jmin((int)x.size() - 1, (int)std::floor(t + half));
        double s = 0.0;
        for (int k = k0; k <= k1; ++k) {
            const double d = t - (double)k, u = d / half;
            const double sinc = std::abs(d) < 1e-9 ? 1.0 : std::sin(kPi * g * d) / (kPi * g * d);
            const double win = 0.42 + 0.5 * std::cos(kPi * u) + 0.08 * std::cos(2.0 * kPi * u);
            s += x[(size_t)k] * g * sinc * win;
        }
        y[(size_t)j] = (float)(s / ratio);
    }
    return y;
}

// ---------------------------------------------------------------- KEMAR data
struct Hrirs {
    double rate = 44100.0;
    int taps = 0;
    struct Position { float az, el; std::array<std::vector<float>, 2> ear; };
    std::vector<Position> positions;
    std::map<int, std::vector<int>> rings; // elevation -> positions
    std::vector<double> dfFreqs, dfInverseDb; // diffuse-field equalisation

    bool load() {
        const auto* d = reinterpret_cast<const unsigned char*>(BinaryData::kemar_hrir_bin);
        const size_t size = (size_t)BinaryData::kemar_hrir_binSize;
        if (size < 16 || std::memcmp(d, "KMR1", 4) != 0) return false;
        juce::MemoryInputStream in(d + 4, size - 4, false);
        const int count = in.readInt();
        taps = in.readInt();
        rate = in.readFloat();
        if (count <= 0 || taps <= 0 || (size_t)count * (12 + 4 * (size_t)taps) + 16 > size) return false;
        positions.resize((size_t)count);
        for (auto& p : positions) {
            p.az = in.readFloat();
            p.el = in.readFloat();
            const float scale = in.readFloat() / 32767.0f;
            for (auto& e : p.ear) {
                e.resize((size_t)taps);
                for (auto& s : e) s = (float)in.readShort() * scale;
            }
        }
        for (int i = 0; i < count; ++i) rings[juce::roundToInt(positions[(size_t)i].el)].push_back(i);
        makeDiffuseField();
        return true;
    }

    // The average power over every direction (weighted by the area each
    // stands for), smoothed to a third of an octave, inverted.
    void makeDiffuseField() {
        constexpr size_t n = 512;
        std::vector<double> power(n / 2 + 1, 0.0);
        double total = 0.0;
        for (const auto& [el, ids] : rings) {
            const double weight = std::cos(el * kPi / 180.0) / (double)ids.size();
            for (int id : ids)
                for (const auto& e : positions[(size_t)id].ear) {
                    std::vector<Cx> a(n);
                    for (size_t i = 0; i < e.size() && i < n; ++i) a[i] = e[i];
                    fft(a, false);
                    for (size_t k = 0; k <= n / 2; ++k) power[k] += weight * std::norm(a[k]);
                    total += weight;
                }
        }
        std::vector<double> f, db;
        for (size_t k = 1; k <= n / 2; ++k) {
            f.push_back((double)k * rate / (double)n);
            db.push_back(10.0 * std::log10(juce::jmax(power[k] / total, 1e-12)));
        }
        // Third-octave smoothing on the log-frequency axis.
        std::vector<double> smooth(db.size());
        for (size_t i = 0; i < f.size(); ++i) {
            double s = 0.0, w = 0.0;
            for (size_t j = 0; j < f.size(); ++j)
                if (std::abs(std::log2(f[j] / f[i])) <= 1.0 / 6.0) { s += db[j]; w += 1.0; }
            smooth[i] = s / w;
        }
        // Inverted; held below 150 Hz and above 16 kHz, where the measurement says
        // little (the bass is set flat later, from the speakers' own sum).
        const double at1k = interpolateDb(f, smooth, 1000.0);
        const double lo = interpolateDb(f, smooth, 150.0), hi = interpolateDb(f, smooth, 16000.0);
        dfFreqs = f;
        dfInverseDb.resize(f.size());
        for (size_t i = 0; i < f.size(); ++i) {
            const double v = f[i] < 150.0 ? lo : f[i] > 16000.0 ? hi : smooth[i];
            dfInverseDb[i] = juce::jlimit(-15.0, 15.0, at1k - v);
        }
    }

    int nearest(double az, double el) const {
        const int ring = juce::jlimit(-40, 90, juce::roundToInt(el / 10.0) * 10);
        const auto it = rings.find(ring);
        if (it == rings.end()) return 0;
        az = std::fmod(std::fmod(az, 360.0) + 360.0, 360.0);
        int best = it->second.front();
        double bestD = 1e9;
        for (int id : it->second) {
            double d = std::abs(positions[(size_t)id].az - az);
            d = juce::jmin(d, 360.0 - d);
            if (d < bestD) { bestD = d; best = id; }
        }
        return best;
    }
};

const Hrirs* hrirs() {
    static const std::unique_ptr<Hrirs> data = [] {
        auto h = std::make_unique<Hrirs>();
        return h->load() ? std::move(h) : nullptr;
    }();
    return data.get();
}

float field(const juce::String& key, const juce::String& name, float fallback) {
    for (const auto& part : juce::StringArray::fromTokens(key, "|", ""))
        if (part.startsWith(name + "=")) return part.fromFirstOccurrenceOf("=", false, false).getFloatValue();
    return fallback;
}

bool loadSpeaker(const juce::String& name, std::vector<double>& f, std::vector<double>& db, juce::String& error) {
    const auto file = speakerFolder().getChildFile(name + ".txt");
    if (!file.existsAsFile() || !parseResponse(file.loadFileAsString(), f, db)) {
        error = "The speaker measurement \"" + name + "\" was not found in " + speakerFolder().getFullPathName() + ".";
        return false;
    }
    // Level at 500 Hz to 2 kHz as 0 dB; deep notches and huge peaks limited.
    double sum = 0.0;
    int count = 0;
    for (double hz = 500.0; hz <= 2000.0; hz *= 1.05) { sum += interpolateDb(f, db, hz); ++count; }
    const double ref = sum / count;
    for (auto& v : db) v = juce::jlimit(-40.0, 20.0, v - ref);
    return true;
}

} // namespace

// ---------------------------------------------------------------- keys
bool isBeq(const juce::String& key) { return key.startsWith("BEQ|"); }

juce::String encode(const Settings& s) {
    juce::String k = "BEQ|angle=" + juce::String(juce::roundToInt(s.angle)) + "|amount=" + juce::String(s.amount, 2)
                     + "|size=" + juce::String(s.size, 2) + "|tone=" + juce::String(s.tone, 1)
                     + "|balance=" + juce::String(s.balance == kDiffuseField ? 1 : 0);
    if (s.speaker.isNotEmpty()) k << "|speaker=" << s.speaker;
    return k;
}

Settings decode(const juce::String& key) {
    Settings s;
    s.angle = juce::jlimit(10.0f, 90.0f, field(key, "angle", 30.0f));
    s.amount = juce::jlimit(0.0f, 1.0f, field(key, "amount", 0.0f));
    s.size = juce::jlimit(0.0f, 1.0f, field(key, "size", 0.3f));
    s.tone = juce::jlimit(-2.0f, 0.5f, field(key, "tone", 0.0f));
    s.balance = field(key, "balance", 0.0f) > 0.5f ? kDiffuseField : kYourTarget;
    for (const auto& part : juce::StringArray::fromTokens(key, "|", ""))
        if (part.startsWith("speaker=")) s.speaker = part.fromFirstOccurrenceOf("=", false, false);
    return s;
}

juce::String describe(const Settings& s) {
    juce::String name = "BEQ room";
    for (const auto& p : presets)
        if (std::abs(p.amount - s.amount) < 0.005f && (p.amount == 0.0f || std::abs(p.size - s.size) < 0.005f)) {
            name = p.name;
            break;
        }
    if (juce::roundToInt(s.angle) != 30) name << " " << juce::roundToInt(s.angle) << juce::String::fromUTF8("\xc2\xb0");
    if (s.speaker.isNotEmpty()) name << ", " << s.speaker;
    return name;
}

// ---------------------------------------------------------------- speakers
juce::File speakerFolder() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Born To EQ The World").getChildFile("speakers");
}

juce::StringArray speakers() {
    juce::StringArray names;
    for (const auto& f : speakerFolder().findChildFiles(juce::File::findFiles, false, "*.txt"))
        names.add(f.getFileNameWithoutExtension());
    names.sortNatural();
    return names;
}

bool parseResponse(const juce::String& text, std::vector<double>& freqs, std::vector<double>& db) {
    std::vector<std::pair<double, double>> points;
    for (auto line : juce::StringArray::fromLines(text)) {
        line = line.trim();
        if (line.isEmpty()) continue;
        juce::StringArray tokens;
        if (line.containsChar(';')) tokens.addTokens(line.replaceCharacter(',', '.'), ";", "\"");
        else tokens.addTokens(line, ", \t", "\"");
        tokens.trim();
        tokens.removeEmptyStrings();
        if (tokens.size() < 2) continue;
        const auto isNumber = [](const juce::String& t) {
            return t.containsOnly("0123456789.-+eE") && t.containsAnyOf("0123456789");
        };
        if (!isNumber(tokens[0]) || !isNumber(tokens[1])) continue; // headers, REW's "*" notes
        const double hz = tokens[0].getDoubleValue(), level = tokens[1].getDoubleValue();
        if (hz > 0.0 && std::isfinite(level)) points.emplace_back(hz, level);
    }
    std::sort(points.begin(), points.end());
    freqs.clear();
    db.clear();
    for (const auto& [hz, level] : points)
        if (freqs.empty() || hz > freqs.back() * 1.0001) { freqs.push_back(hz); db.push_back(level); }
    return freqs.size() >= 10 && freqs.front() <= 200.0 && freqs.back() >= 5000.0;
}

bool importSpeaker(const juce::File& file, juce::String& name, juce::String& error) {
    std::vector<double> f, db;
    if (!parseResponse(file.loadFileAsString(), f, db)) {
        error = "No frequency response found in " + file.getFileName()
                + ". BEQ reads text with a frequency (Hz) and a level (dB) on each line, covering at least 200 Hz to 5 kHz.";
        return false;
    }
    name = juce::File::createLegalFileName(file.getFileNameWithoutExtension()).replaceCharacter('|', '-').trim();
    if (name.isEmpty()) name = "Speaker";
    speakerFolder().createDirectory();
    if (!file.copyFileTo(speakerFolder().getChildFile(name + ".txt"))) {
        error = "Could not copy the measurement to " + speakerFolder().getFullPathName() + ".";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- the room
bool render(const Settings& s, double fs, juce::AudioBuffer<float>& ir, juce::String& error) {
    const auto* data = hrirs();
    if (data == nullptr) { error = "BEQ's head measurements are missing from this build."; return false; }

    // Room shape from the size: a small booth to a hall.
    const double size = s.size, amount = s.amount;
    const double width = 3.2 + 10.8 * size, length = width * 1.25, height = 2.5 + 4.0 * size;
    const double rt60 = 0.2 + 1.2 * std::pow(size, 1.3);
    const double early = 0.03 + 0.05 * size; // reflections worked out exactly up to here, then the tail
    const double volume = width * length * height, surface = 2.0 * (width * length + width * height + length * height);
    const double absorption = juce::jlimit(0.03, 0.9, 0.161 * volume / (surface * rt60)); // Sabine
    const double reflect = std::sqrt(1.0 - absorption);
    const double distance = 1.2 + 1.6 * size;
    struct { double x, y; } const ear { length * 0.42, width * 0.5 };
    const double earHeight = 1.2;
    const double angle = juce::jlimit(10.0, 90.0, (double)s.angle) * kPi / 180.0;

    // The head measurements at this sample rate, made as they are needed.
    std::map<int, std::array<std::vector<float>, 2>> atRate;
    auto hrir = [&](int id) -> const std::array<std::vector<float>, 2>& {
        auto it = atRate.find(id);
        if (it == atRate.end()) {
            std::array<std::vector<float>, 2> e;
            for (int c = 0; c < 2; ++c) e[(size_t)c] = resample(data->positions[(size_t)id].ear[(size_t)c], data->rate, fs);
            it = atRate.emplace(id, std::move(e)).first;
        }
        return it->second;
    };

    const int hrirLength = (int)std::ceil(data->taps * fs / data->rate) + 32;
    const int earlyLength = (int)std::ceil(early * fs) + hrirLength;
    const double wallCut = 1.0 - std::exp(-2.0 * kPi * 7000.0 / fs); // each bounce dulls the sound a little

    // early[speaker][ear], before the walls' dulling: one buffer per bounce count.
    std::array<std::array<std::vector<float>, 2>, 2> earlyPart;
    for (int sp = 0; sp < 2; ++sp) {
        const double side = sp == 0 ? 1.0 : -1.0; // left speaker toward +y (your left)
        double sx = ear.x + distance * std::cos(angle), sy = ear.y + side * distance * std::sin(angle);
        sx = juce::jmin(sx, length - 0.3);
        sy = juce::jlimit(0.3, width - 0.3, sy);
        const double sz = earHeight;
        const double direct = std::hypot(sx - ear.x, sy - ear.y);
        std::map<int, std::array<std::vector<float>, 2>> byBounce;
        const double reach = direct + kSpeedOfSound * early;
        const int nx = (int)std::ceil(reach / (2.0 * length)) + 1, ny = (int)std::ceil(reach / (2.0 * width)) + 1,
                  nz = (int)std::ceil(reach / (2.0 * height)) + 1;
        for (int mx = -nx; mx <= nx; ++mx)
            for (int px = 0; px < 2; ++px)
                for (int my = -ny; my <= ny; ++my)
                    for (int py = 0; py < 2; ++py)
                        for (int mz = -nz; mz <= nz; ++mz)
                            for (int pz = 0; pz < 2; ++pz) {
                                const int bounces = std::abs(mx - px) + std::abs(mx) + std::abs(my - py) + std::abs(my)
                                                    + std::abs(mz - pz) + std::abs(mz);
                                if (bounces > 0 && amount <= 0.0) continue;
                                const double ix = (1 - 2 * px) * sx + 2.0 * mx * length - ear.x;
                                const double iy = (1 - 2 * py) * sy + 2.0 * my * width - ear.y;
                                const double iz = (1 - 2 * pz) * sz + 2.0 * mz * height - earHeight;
                                const double dist = std::sqrt(ix * ix + iy * iy + iz * iz);
                                if (dist > reach) continue;
                                const double gain = (direct / dist) * std::pow(reflect, bounces) * (bounces > 0 ? amount : 1.0);
                                const double az = std::atan2(iy, ix) * 180.0 / kPi;
                                const double el = std::atan2(iz, std::hypot(ix, iy)) * 180.0 / kPi;
                                const auto& h = hrir(data->nearest(az, el));
                                const int at = juce::roundToInt((dist - direct) / kSpeedOfSound * fs);
                                auto& slot = byBounce[bounces];
                                for (int e = 0; e < 2; ++e) {
                                    auto& buf = slot[(size_t)e];
                                    if (buf.empty()) buf.assign((size_t)earlyLength, 0.0f);
                                    const auto& src = h[(size_t)e];
                                    for (size_t i = 0; i < src.size() && at + (int)i < earlyLength; ++i)
                                        buf[(size_t)at + i] += (float)gain * src[i];
                                }
                            }
        for (int e = 0; e < 2; ++e) {
            auto& out = earlyPart[(size_t)sp][(size_t)e];
            out.assign((size_t)earlyLength, 0.0f);
            for (auto& [bounces, slot] : byBounce) {
                auto& buf = slot[(size_t)e];
                for (int b = 0; b < bounces; ++b) { // a gentle low pass per bounce
                    float y = 0.0f;
                    for (auto& v : buf) { y += (float)wallCut * (v - y); v = y; }
                }
                for (size_t i = 0; i < out.size(); ++i) out[i] += buf[i];
            }
        }
    }

    // Diffuse-field equalisation of the sound through the ears.
    const auto df = minimumPhase([data](double hz) { return interpolateDb(data->dfFreqs, data->dfInverseDb, hz); }, fs, 12, 2048);
    for (auto& sp : earlyPart)
        for (auto& e : sp) e = convolve(e, df);

    // The tail: noise that fades at the room's decay time (slower in the bass,
    // faster in the treble), different for each path so it sounds spacious,
    // starting at the level the reflections have reached.
    const int start = (int)std::round(early * fs), fade = (int)std::round(0.01 * fs);
    const int total = amount > 0.0 ? start + (int)std::ceil(rt60 * 80.0 / 60.0 * fs) : (int)earlyPart[0][0].size();
    std::array<std::array<std::vector<float>, 2>, 2> out;
    double level = 0.0;
    if (amount > 0.0) {
        for (const auto& sp : earlyPart)
            for (const auto& e : sp)
                for (int i = start - 2 * fade; i < start - fade; ++i) level += (double)e[(size_t)i] * e[(size_t)i];
        level /= 4.0 * fade;
    }
    for (int sp = 0; sp < 2; ++sp)
        for (int e = 0; e < 2; ++e) {
            auto& o = out[(size_t)sp][(size_t)e];
            const auto& src = earlyPart[(size_t)sp][(size_t)e];
            o.assign((size_t)juce::jmax(total, amount > 0.0 ? 0 : (int)src.size()), 0.0f);
            for (size_t i = 0; i < src.size() && i < o.size(); ++i) {
                float w = 1.0f;
                if (amount > 0.0 && (int)i >= start - fade)
                    w = (int)i >= start ? 0.0f : 0.5f * (1.0f + std::cos((float)kPi * (float)((int)i - (start - fade)) / (float)fade));
                o[i] = src[i] * w;
            }
            if (amount <= 0.0 || level <= 0.0) continue;
            juce::Random random(1234 + sp * 2 + e);
            const double lowCut = 1.0 - std::exp(-2.0 * kPi * 400.0 / fs), highCut = 1.0 - std::exp(-2.0 * kPi * 4000.0 / fs);
            const double scale = std::sqrt(level * 3.0); // uniform noise has a mean square of 1/3
            double low = 0.0, below4k = 0.0;
            for (int i = start - fade; i < total; ++i) {
                const double w = random.nextDouble() * 2.0 - 1.0;
                low += lowCut * (w - low);
                below4k += highCut * (w - below4k);
                const double t = (double)(i - start) / fs;
                const double decay = -6.91 * t / rt60;
                const double v = low * std::exp(decay / 1.15) + (below4k - low) * std::exp(decay) + (w - below4k) * std::exp(decay / 0.55);
                double in = 1.0;
                if (i < start) in = 0.5 * (1.0 - std::cos(kPi * (double)(i - (start - fade)) / (double)fade));
                o[(size_t)i] += (float)(v * scale * in);
            }
            for (int i = 0; i < fade && i < total; ++i) o[(size_t)(total - 1 - i)] *= (float)i / (float)fade;
        }

    // Balance. "Your target": a sound in the centre comes out flat, so the room
    // keeps the tone of whatever headphone target you use and only adds the
    // speakers' place and the room. "Diffuse field": the ears as they are, for a
    // diffuse-field target (still flat below 250 Hz, where a head changes
    // nothing but the measurement is unreliable). Then the Tone tilt.
    if (s.balance != kRaw) {
        Settings dry = s;
        dry.amount = 0.0f;
        dry.tone = 0.0f;
        dry.speaker = {};
        dry.balance = kRaw;
        juce::AudioBuffer<float> centre;
        if (!render(dry, fs, centre, error)) return false;
        const size_t n = nextPow2(juce::jmax((size_t)16384, (size_t)centre.getNumSamples()));
        std::vector<Cx> sum(n);
        for (int i = 0; i < centre.getNumSamples() && (size_t)i < n; ++i)
            sum[(size_t)i] = (double)centre.getSample(0, i) + (double)centre.getSample(2, i); // LL + RL
        fft(sum, false);
        std::vector<double> f, db, smooth;
        for (size_t k = 1; k < n / 2; ++k) {
            f.push_back((double)k * fs / (double)n);
            db.push_back(10.0 * std::log10(juce::jmax(std::norm(sum[k]), 1e-12)));
        }
        // Third-octave smoothing, on a log grid of 1/48 octave.
        std::vector<double> gf, gdb;
        for (double hz = 20.0; hz <= juce::jmin(20000.0, fs * 0.45); hz *= std::pow(2.0, 1.0 / 48.0)) {
            const auto lo = std::lower_bound(f.begin(), f.end(), hz * std::pow(2.0, -1.0 / 6.0));
            const auto hi = std::upper_bound(f.begin(), f.end(), hz * std::pow(2.0, 1.0 / 6.0));
            double p = 0.0;
            int c = 0;
            for (auto it = lo; it != hi; ++it) { p += std::pow(10.0, db[(size_t)(it - f.begin())] / 10.0); ++c; }
            gf.push_back(hz);
            gdb.push_back(c > 0 ? 10.0 * std::log10(p / c) : interpolateDb(f, db, hz));
        }
        const double ref = interpolateDb(gf, gdb, 1000.0);
        const bool natural = s.balance == kDiffuseField;
        const double slope = s.tone;
        const auto balance = minimumPhase([&](double hz) {
            double flat = juce::jlimit(-12.0, 12.0, ref - interpolateDb(gf, gdb, juce::jlimit(30.0, 18000.0, hz)));
            if (natural) { // only the bass, faded out from 250 to 500 Hz
                const double w = juce::jlimit(0.0, 1.0, std::log2(500.0 / juce::jmax(hz, 1.0)));
                flat *= w;
            }
            const double tilt = juce::jlimit(-12.0, 8.0, slope * std::log2(juce::jlimit(30.0, 16000.0, hz) / 1000.0));
            return flat + tilt;
        }, fs, 14, 8192);
        for (auto& sp : out)
            for (auto& e : sp) e = convolve(e, balance);
    }

    // The speaker's own sound, on every path.
    if (s.speaker.isNotEmpty()) {
        std::vector<double> f, db;
        if (!loadSpeaker(s.speaker, f, db, error)) return false;
        const auto speaker = minimumPhase([&](double hz) { return interpolateDb(f, db, hz); }, fs, 14, 8192);
        for (auto& sp : out)
            for (auto& e : sp) e = convolve(e, speaker);
    }

    // Level: a centred sound (both inputs) reaches the left ear at 0 dB on
    // average from 300 Hz to 3 kHz, so turning the room on keeps the loudness.
    {
        const auto& a = out[0][0];
        const auto& b = out[1][0];
        const size_t n = nextPow2(a.size());
        std::vector<Cx> sum(n);
        for (size_t i = 0; i < a.size(); ++i) sum[i] = (double)a[i] + (double)(i < b.size() ? b[i] : 0.0f);
        fft(sum, false);
        double power = 0.0;
        int count = 0;
        for (size_t k = 1; k < n / 2; ++k) {
            const double hz = (double)k * fs / (double)n;
            if (hz >= 300.0 && hz <= 3000.0) { power += std::norm(sum[k]); ++count; }
        }
        const double gain = count > 0 && power > 0.0 ? 1.0 / std::sqrt(power / count) : 1.0;
        for (auto& sp : out)
            for (auto& e : sp)
                for (auto& v : e) v *= (float)gain;
    }

    // Start where the sound does (the ears' measurements begin with a little silence).
    float peak = 0.0f;
    for (const auto& sp : out)
        for (const auto& e : sp)
            for (float v : e) peak = juce::jmax(peak, std::abs(v));
    size_t first = out[0][0].size();
    for (const auto& sp : out)
        for (const auto& e : sp)
            for (size_t i = 0; i < e.size(); ++i)
                if (std::abs(e[i]) > peak * 1e-3f) { first = juce::jmin(first, i); break; }
    first = first > 8 ? first - 8 : 0;
    size_t len = 0;
    for (const auto& sp : out)
        for (const auto& e : sp) len = juce::jmax(len, e.size());
    len -= juce::jmin(len, first);
    ir.setSize(4, (int)len);
    ir.clear();
    const std::vector<float>* order[] = { &out[0][0], &out[0][1], &out[1][0], &out[1][1] }; // LL, LR, RL, RR
    for (int c = 0; c < 4; ++c)
        for (size_t i = first; i < order[c]->size(); ++i) ir.setSample(c, (int)(i - first), (*order[c])[i]);
    error = {};
    return true;
}

} // namespace BeqRoom
