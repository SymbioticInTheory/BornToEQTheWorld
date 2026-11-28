#pragma once

#include <list>
#include <map>
#include <juce_core/juce_core.h>
#include "dsp/CurveLibrary.h"
#include "dsp/HeadphoneLibrary.h"

// dearVR's headphone targets, made on your computer from your installed dearVR
// MIX. Nothing from dearVR ships with BEQ.
//
// dearVR's "Spatial Headphone Compensation" (hpc.dat) holds one filter per
// supported headphone model, tuned so that headphone matches the reference its
// room rendering expects. Adding a model's filter to BEQ's measurement of the
// same model gives that reference as a curve; the middle of those curves over
// every model measured by oratory1990 (one rig, so they compare) is the
// "dearVR" target. For any measured headphone BEQ then builds the curve from
// its measurement to that target, the way "Sound like another headphone" does.
// For a model dearVR has its own filter for, "dearVR (exact)" plays that
// filter as it is.
//
// The first time hpc.dat is found in dearVR's folder it is copied into BEQ's
// settings folder, so the targets stay after dearVR is uninstalled.
class DearVrTargets {
public:
    // Shown as "S target" (Kyle's name for it). Sessions saved before the rename
    // used "dearVR"; legacyKey() maps those keys to the new names.
    static inline const std::string kSource = "S target";
    static inline const std::string kTarget = "S target", kExactTarget = "S target (exact)";
    static juce::String legacyKey(const juce::String& key) {
        if (!key.startsWith("dearVR|")) return key;
        return "S target|" + key.fromFirstOccurrenceOf("dearVR|", false, false).replace("|dearVR", "|S target");
    }
    static bool isDearVr(const bteq::HeadphoneProfile* p) { return p != nullptr && p->source == kSource; }

    // Message thread. Reads hpc.dat on first use, at the library's GraphicEQ frequencies.
    bool load(const std::vector<double>& freqs);
    bool available() const { return !models.empty(); }

    // The dearVR profiles for a headphone (empty when it has no measurement and
    // no dearVR filter). `curves` is the measurement library. Pointers stay valid.
    std::vector<const bteq::HeadphoneProfile*> profilesFor(const std::string& headphone, const bteq::CurveLibrary& curves);
    // Whether profilesFor has already been worked out for this headphone (no curves needed then).
    bool cached(const std::string& headphone) const { return built.count(headphone) > 0; }
    std::vector<const bteq::HeadphoneProfile*> cachedProfilesFor(const std::string& headphone) const;

    // For the advanced graph: the measurement used and the target, 0 dB at 1 kHz.
    struct Curves { std::vector<float> measured, target; juce::String measuredFrom; };
    const Curves* curvesFor(const bteq::HeadphoneProfile* p) const;

    static juce::File savedCopy(); // in BEQ's settings folder
    // Parses hpc.dat: model names and their minimum-phase filters at 48 kHz.
    struct Model { std::string name, key; std::vector<float> ir; std::vector<double> db; std::string libraryName; };
    static std::vector<Model> parse(const juce::MemoryBlock& data);
    static std::string searchKey(const std::string& s);

private:
    void buildTarget(const bteq::CurveLibrary& curves);

    std::vector<double> freqs;
    std::vector<Model> models;
    bool tried = false, targetBuilt = false;
    std::vector<double> target; // dB, 0 at 1 kHz; empty if too few models were measured
    int targetModels = 0;
    std::map<std::string, std::list<bteq::HeadphoneProfile>> built;
    std::map<const bteq::HeadphoneProfile*, Curves> curveInfo;
};
