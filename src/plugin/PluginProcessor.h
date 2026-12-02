#pragma once

#include <optional>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "BeqRoom.h"
#include "dsp/CurveLibrary.h"
#include "dsp/GraphicEq.h"
#include "dsp/HeadphoneLibrary.h"
#include "ApoBridge.h"
#include "DearVrRoom.h"
#include "DearVrTargets.h"
#include "SonarworksTarget.h"
#include "Spectrum.h"
#include "Loopback.h"

#include <array>
#include <atomic>
#include <list>
#include <map>
#include <memory>

// The headphone library, decompressed and parsed once per process and shared
// by every instance of the plugin.
struct LibraryHolder {
    LibraryHolder();
    bteq::HeadphoneLibrary library;
    bool loaded = false;
};

// Measurements and targets for the advanced graph. Loaded the first time the
// advanced view is opened, then shared by every instance.
struct CurvesHolder {
    CurvesHolder();
    bteq::CurveLibrary curves;
    bool loaded = false;
};

// Presets you make yourself, kept for every headphone in
// %APPDATA%/Born To EQ The World/custom-presets.xml and shared by every
// instance. Message thread only. A std::list, so profile pointers stay valid.
struct CustomPresetStore {
    static inline const std::string kSource = "Custom";
    CustomPresetStore(); // loads the file
    std::list<bteq::HeadphoneProfile> presets;
    bteq::HeadphoneProfile* find(const std::string& headphone, const std::string& name);
    void save() const;
    static juce::File file();
};

class BteqProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    BteqProcessor();
    ~BteqProcessor() override;

    // AudioProcessor
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override { room.release(); }
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    using AudioProcessor::processBlock;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.4 + room.tailSeconds(); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Used by the editor (message thread only).
    // The headphone library. In Low memory mode it is only kept while a BEQ window
    // is open; the processor keeps its own copy of the selected headphone's profiles.
    const bteq::HeadphoneLibrary& library() const { return lib().library; }
    bool libraryLoaded() const { return lib().loaded; }
    bool libraryInMemory() const { const juce::ScopedLock sl(libLock); return holder.has_value(); }
    // Low memory mode (settings.xml lowMemory), shared by every BEQ in this process.
    static bool lowMemoryMode() { return lowMemoryFlag().load(); }
    static void setLowMemoryMode(bool on);
    void releaseLibraryIfUnused(); // frees it in Low memory mode when no window is open
    void selectHeadphone(const juce::String& name);
    void selectProfile(int indexWithinHeadphone);
    juce::String selectedHeadphone() const { return headphoneName; }
    int selectedProfileIndex() const { return profileIndex; }
    const bteq::HeadphoneProfile* selectedProfile() const;
    // The selected headphone's profiles: the library's, then your own presets.
    std::vector<const bteq::HeadphoneProfile*> profilesFor(const juce::String& headphone) const;
    static bool isCustom(const bteq::HeadphoneProfile* p) { return p != nullptr && p->source == CustomPresetStore::kSource; }
    bool selectedIsCustom() const;
    // Your own presets for the selected headphone. Editing one changes the preset itself.
    juce::String addCustomPreset(const juce::String& name, const bteq::ParametricPreset& preset); // selects it; returns the name used
    // A Wavelet / GraphicEQ curve as your own preset (played by the graphic EQ). Selects it; returns the name used.
    juce::String addCustomGraphicPreset(const juce::String& name, const std::vector<double>& freqs, const std::vector<double>& gainsDb);
    void renameCustomPreset(int profileIndex, const juce::String& name);
    void deleteCustomPreset(int profileIndex);
    bool graphicAvailable() const;
    bool graphicModeActive() const;
    double amount() const; // 0..1, 0 when bypassed
    double currentPreampDb() const; // what is applied now (scaled by the correction amount)

    // Your own changes to a profile, kept per profile and saved with the session.
    struct ProfileEdit {
        bool filtersEdited = false, preampEdited = false;
        std::vector<bteq::FilterSpec> filters;
        double preampDb = 0;
    };
    bteq::ParametricPreset effectiveParametric() const; // published filters with your edits applied
    double publishedPreampDb() const;                   // preamp before any edits
    double preampSettingDb() const;                     // preamp at 100% correction, with your edit
    std::vector<double> graphicShapeDb() const;         // graphic curve with the published preamp taken out
    bool selectionEdited() const;
    void setFilter(int index, const bteq::FilterSpec& spec);
    void setPreamp(double db);
    void resetEdits();
    void resetPreamp(); // back to the published preamp, keeping filter edits

    // Make the selected headphone sound like another one (graphic EQ built
    // from the two measurements). Empty name turns it off.
    struct Match {
        bool active = false, sameRig = true;
        std::vector<double> shape, ownMeasured, otherMeasured;
        double preampDb = 0;
        juce::String source; // where the other headphone's measurement comes from
    };
    void setMatch(const juce::String& otherHeadphone);
    juce::String matchedHeadphone() const { return matchName; }
    const Match& currentMatch() const { return match; }
    const bteq::CurveLibrary* curveLibrary(); // loaded on first use
    // The measurement and target behind a target BEQ works out itself (S target, Sonarworks).
    const DearVrTargets::Curves* dearVrCurves(const bteq::HeadphoneProfile* p) const {
        if (const auto* c = sonarworks->curvesFor(p)) return c;
        return dearVr->curvesFor(p);
    }

    // Your own EQ on top of the correction: always parametric, not scaled by
    // the correction amount, saved with the session and with saved profiles.
    struct MyEq {
        bool on = true;
        std::vector<bteq::FilterSpec> bands;
        double gainDb = 0;     // its own gain knob
        bool autoGain = false; // when on, the gain follows the recommended value
    };
    static std::vector<bteq::FilterSpec> defaultMyEqBands();
    MyEq myEq() const;
    void setMyEqBand(int index, const bteq::FilterSpec& spec);
    void setMyEqOn(bool on);
    void resetMyEq();
    // Off: one My EQ for everything (it stays as you change target or load a
    // saved profile). On: each target has its own, and saved profiles keep theirs.
    bool myEqPerTarget() const { return myEqPerTargetFlag; }
    void setMyEqPerTarget(bool perTarget);
    bool myEqEdited() const;  // any band moved from 0 dB
    bool myEqActive() const;  // on and doing something
    double myEqGainNowDb() const { return myEqPreampDb.load(); }          // gain applied now
    double myEqRecommendedDb() const { return myEqRecommended.load(); }   // minus its highest boost, so it can't clip
    void setMyEqGain(double db);
    void setMyEqAutoGain(bool on);

    // Snapshot of the current choice (headphone, profile, mode, correction and
    // your edits), used by the saved profiles menu.
    juce::ValueTree makeSnapshot() const;
    void loadSnapshot(const juce::ValueTree& snapshot);

    // Standalone only: send the EQ to Equalizer APO so it applies to the whole
    // system, like Peace. Saved with the session.
    bool standaloneUi = false; // set from the wrapper type
    bool apoOutput() const { return apoWanted; }
    void setApoOutput(bool on);
    juce::String apoError() const { return apo.writeError().isNotEmpty() ? apo.writeError() : apoProblem; }
    juce::String apoFolder() const { return apo.folder().getFullPathName(); }
    juce::String apoConfigText() const; // what BEQ's file in APO's config folder says now

    // Hear only one filter while its point is held (Alt- or Ctrl-click on the graph).
    void listenTo(const bteq::FilterSpec& f);
    void stopListening();
    bool listening() const { return listen.type.load() != 0; }
    // The band you hear while listening, from lo to hi Hz (the band pass's -3 dB
    // points, or up to / down from the corner of a low or high pass). False when off.
    bool listenRegion(double& lo, double& hi, double& centre) const;

    juce::String selectRoom(const juce::String& scene);
    juce::String activeRoom() const;
    // The last BEQ room settings used (angle, speaker...), so a preset keeps them. Saved with the session.
    juce::String lastBeqRoom = BeqRoom::encode({});
    juce::StringArray roomScenes() const { return room.scenes(); }
    // What the Room button shows: a dearVR scene's name, or the BEQ room's preset.
    static juce::String roomName(const juce::String& scene) {
        return BeqRoom::isBeq(scene) ? BeqRoom::describe(BeqRoom::decode(scene)) : scene;
    }

    int accentIndex = 0; // UI colour choice, saved with the session
    bool editingMyEq = false;  // UI: graph and cards show My EQ
    bool sidebarCollapsed = false, headphoneCollapsed = false, targetCollapsed = false; // UI, saved with the session
    bool controlsCollapsed = false; // UI: the boxes under the graph hidden so the graph is taller, saved with the session
    bool advancedView = false; // UI: target and result curves, saved with the session
    bool analyserOn = false;   // UI: spectrum behind the curve, saved with the session
    // The analyser's input: the audio thread copies samples only while a view is registered.
    bteq::spectrum::Tap spectrumTap;
    double currentSampleRate() const { return sampleRate; }
    // The sample rate of what the tap holds (the loopback's, when it is listening).
    double analyserRate() const { return spectrumTap.external.load() && spectrumTap.rate.load() > 0 ? spectrumTap.rate.load() : sampleRate; }
    // Standalone: the analyser hears what Windows plays (BEQ's own audio device
    // has no input while Equalizer APO does the EQ).
    bool analyserHearsSystem() const { return spectrumTap.external.load(); }
    // ...and Equalizer APO is applying BEQ's EQ to it, so "before correction" is
    // that sound with BEQ's response taken back out.
    bool analyserUndoesEq() const { return spectrumTap.external.load() && apoRunning.load(); }
    // What BEQ's EQ does at each frequency, in dB: by default all of it, the same as
    // apoConfigText() (correction, My EQ, preamp, trim; 0 when bypassed). Either part
    // can be left out: the correction (with its preamp and the trim) or My EQ (with its gain).
    std::vector<double> appliedResponseDb(const std::vector<double>& freqs, bool correction = true, bool myEq = true) const;
    // Analyser settings, shared by every BEQ (settings.xml "analyser").
    // Message thread only; analyserVersion() changes whenever they do, so open views can follow.
    static const bteq::spectrum::Settings& analyserSettings();
    static void setAnalyserSettings(const bteq::spectrum::Settings&, bool writeFile = true);
    static int analyserVersion();
    static juce::File settingsFile();
    int hiddenCurves = 0;      // UI: bit mask of curves switched off in the advanced legend
    static constexpr int kHideSimpleCurve = 1 << 4; // ...and the correction curve in the simple view
    float uiScale = 0.0f;      // UI: window scale, 0 = use the last scale picked in any instance
    juce::AudioProcessorValueTreeState params;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void timerCallback() override;
    void rebuild(bool force);
    void buildParametric(const bteq::HeadphoneProfile* p, double k, double sr);
    void buildGraphic(const bteq::HeadphoneProfile* p, double k, double sr);
    void buildMyEq(double sr);
    void readMyEq(const juce::ValueTree& t);
    static MyEq parseMyEq(const juce::ValueTree& t);
    static void writeMyEq(juce::ValueTree& t, const MyEq& m);
    void syncMyEq(); // per-target mode: swap in the My EQ of the selected target
    void updateApo();
    void updateAnalyserSource();
    DearVrRoom room { *this };
    mutable juce::CriticalSection roomSelectionLock;
    juce::String roomSelection;
    std::optional<juce::String> pendingRoomSelection; // session restore hands loading to the message thread
    ApoBridge apo;
    bool apoWanted = false;
    std::atomic<bool> apoRunning { false }; // the standalone's own audio passes through untouched
    juce::String apoProblem;
    juce::String apoRoomWritten;   // the room whose responses are in APO's folder
    juce::String apoRoomTried;     // the room last written (or tried), so a failure isn't retried every tick
    juce::String roomRecaptureFor; // a room already re-recorded (or tried) at the new sample rate
    bool writeApoRoom(const juce::String& scene, juce::String& error);
    juce::uint32 apoDeviceCheckUntil = 0;
    bool myEqPerTargetFlag = false;
    std::map<juce::String, MyEq> myEqByTarget; // per-target mode, other targets than the selected one
    juce::String myEqKey;                      // the target myEqSettings belongs to in per-target mode
    MyEq myEqSettings;
    int myEqVersion = 0, builtMyEqVersion = -1;
    double builtMyEqRate = 0;
    std::atomic<double> myEqPreampDb { 0.0 }, myEqRecommended { 0.0 };
    std::atomic<bool> myEqRunning { false };

    mutable juce::CriticalSection libLock;
    mutable std::optional<juce::SharedResourcePointer<LibraryHolder>> holder;
    const LibraryHolder& lib() const; // loads it if it isn't in memory
    // A copy of the selected headphone's library profiles, and the graphic EQ
    // frequencies, so the processor doesn't need the library while no window is open.
    mutable std::string cachedHeadphone;
    mutable std::vector<bteq::HeadphoneProfile> cachedProfiles;
    mutable std::vector<double> graphicFreqs;
    mutable int cacheVersion = 0;
    int builtCacheVersion = -1;
    const std::vector<double>& graphicFrequencies() const;
    static std::atomic<bool>& lowMemoryFlag();
    juce::SharedResourcePointer<CustomPresetStore> customs;
    mutable juce::SharedResourcePointer<DearVrTargets> dearVr; // made from your dearVR install, message thread only
    mutable juce::SharedResourcePointer<SonarworksTarget> sonarworks; // message thread only
    bool customsDirty = false;
    bteq::HeadphoneProfile* selectedCustom(); // the selected profile if it is one of your presets
    juce::String uniqueCustomName(const juce::String& wanted, const bteq::HeadphoneProfile* except) const;
    void writeCustom(juce::ValueTree& t) const;  // the selected custom preset, so a session or saved profile carries it
    void readCustom(const juce::ValueTree& t);   // adds it to your presets if it isn't there (another computer)
    juce::CriticalSection buildLock; // selection + engine building

    juce::String headphoneName;
    int profileIndex = 0;
    std::map<juce::String, ProfileEdit> edits; // keyed by profile key
    int editVersion = 0, builtEditVersion = -1;
    const ProfileEdit* currentEdit() const;
    int indexForKey(const juce::String& headphone, const juce::String& key) const;
    juce::String editKey() const;
    void computeMatch();
    juce::String matchName;
    Match match;
    std::unique_ptr<juce::SharedResourcePointer<CurvesHolder>> curvesHolder;

    std::atomic<float>* amountParam = nullptr;
    std::atomic<float>* bypassParam = nullptr;
    std::atomic<float>* modeParam = nullptr;
    std::atomic<float>* trimParam = nullptr;
    std::atomic<float>* monoParam = nullptr;
    juce::SmoothedValue<float> monoMix { 0.0f };

    // Engines are built on the message thread and swapped in on the audio
    // thread without blocking. A swap crossfades from the old engine over
    // 20 ms; the old one is then handed back and freed on the message thread.
    juce::SpinLock swapLock;
    struct IirEngine {
        bteq::ParametricEq eq;
        void reset() { eq.reset(); }
        void process(float* const* ch, int chans, int n) {
            for (int c = 0; c < juce::jmin(chans, eq.numChannels()); ++c) eq.processChannel(c, ch[c], n);
        }
    };
    struct GraphicEngine {
        juce::dsp::Convolution conv;
        int blockSize = 1; // largest block it was prepared for
        void reset() { conv.reset(); }
        // Runs the filter, in pieces if the host sends a block larger than it said it would.
        void process(float* const* ch, int chans, int n) {
            juce::dsp::AudioBlock<float> block(ch, (size_t)chans, (size_t)n);
            for (size_t pos = 0; pos < block.getNumSamples(); pos += (size_t)blockSize) {
                auto part = block.getSubBlock(pos, juce::jmin((size_t)blockSize, block.getNumSamples() - pos));
                conv.process(juce::dsp::ProcessContextReplacing<float>(part));
            }
        }
    };
    template <class E> struct EngineSlot {
        std::unique_ptr<E> active, pending, fading;
        std::atomic<bool> pendingReady { false };
        std::array<std::unique_ptr<E>, 8> retired; // guarded by swapLock
        int fadePos = 0;
        bool usedLastBlock = false;
    };
    EngineSlot<IirEngine> eqSlot, extraSlot;
    EngineSlot<GraphicEngine> graphicSlot;
    template <class E> void publish(EngineSlot<E>& slot, std::unique_ptr<E> engine);
    template <class E> void takePending(EngineSlot<E>& slot);
    template <class E> void runSlot(EngineSlot<E>& slot, juce::AudioBuffer<float>& buffer, int chans, int n);
    template <class E> void retireFading(EngineSlot<E>& slot, bool usedThisBlock);
    template <class E> void freeRetired(EngineSlot<E>& slot);
    void freeAllRetired();
    juce::AudioBuffer<float> fadeBuffer;
    int fadeLength = 960;
    std::atomic<bool> graphicReady { false };

    juce::SmoothedValue<float> trimGain;

    // Listening to one filter: the output through a band pass at that filter's
    // frequency and width (a low or high pass for a shelf), faded in and out.
    struct Listen {
        std::atomic<int> type { 0 }; // 0 off, 1 band pass, 2 low pass, 3 high pass
        std::atomic<float> freq { 1000.0f }, q { 1.0f };
        juce::SmoothedValue<float> mix { 0.0f };
        double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        float lastFreq = 0, lastQ = 0;
        int lastType = 0;
        double x1[2] {}, x2[2] {}, y1[2] {}, y2[2] {};
    } listen;
    void processListen(juce::AudioBuffer<float>&, int chans, int n);
    double sampleRate = 48000;
    int maxBlock = 512;

    // What the engines were last built for.
    const bteq::HeadphoneProfile* builtProfile = nullptr;
    double builtAmount = -1, builtRate = 0;
    bool builtGraphic = false;
    double preampDb = 0;

    SystemLoopback loopback; // declared after spectrumTap, so it stops before the tap goes
    juce::uint32 loopbackCheck = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BteqProcessor)
    JUCE_DECLARE_WEAK_REFERENCEABLE(BteqProcessor)
};
