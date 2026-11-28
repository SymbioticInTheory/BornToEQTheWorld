#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

// BEQ's own room: two speakers in front of you, heard through measured ears.
//
// Each speaker reaches each ear through the MIT KEMAR head measurements
// (bundled, free to use with credit) at the angle you set, so the far ear hears
// it later, quieter and duller: the crosstalk of real speakers. With some room
// added, the walls' reflections (a shoebox room, worked out to the third or so
// bounce) arrive through the measurement for the direction each comes from,
// followed by a reverb tail that fades at the room's decay time. Optionally the
// sound first goes through a speaker's measured frequency response.
//
// The result is four impulse responses (left in to left ear, left to right,
// right to left, right to right), the same form as a recorded dearVR room, so
// it plays through the same convolution in BEQ and in Equalizer APO. It is
// diffuse-field equalised: headphones corrected to a diffuse-field-like target
// hear the room as intended.
namespace BeqRoom {

// How the room's tone is set: flat for a centred sound (keeps your headphone
// target's tone), or the ears' natural response for a diffuse-field target.
enum Balance { kYourTarget = 0, kDiffuseField = 1, kRaw = 2 /* internal */ };

struct Settings {
    float angle = 30.0f;   // degrees each side of centre, 10 to 90
    float amount = 0.0f;   // room: 0 = speakers only (crosstalk), 1 = the room as worked out
    float size = 0.3f;     // 0 = small booth, 1 = hall
    float tone = 0.0f;     // tilt in dB per octave around 1 kHz (negative = darker, like
                           // real speakers in a room: Harman's in-room curve falls about 1 dB/octave)
    int balance = kYourTarget;
    juce::String speaker;  // an imported speaker response, or empty for none
};

struct Preset { const char* name; float amount, size; };
inline constexpr Preset presets[] = {
    { "Speakers only", 0.0f, 0.3f },
    { "Studio", 0.55f, 0.15f },
    { "Control room", 0.7f, 0.3f },
    { "Living room", 0.85f, 0.45f },
    { "Live room", 1.0f, 0.7f },
    { "Hall", 1.0f, 1.0f },
};

// Rooms are chosen by a text key, like dearVR's scene names. BEQ's start "BEQ|".
bool isBeq(const juce::String& key);
juce::String encode(const Settings&);
Settings decode(const juce::String& key);
// A short name for the Room button: the preset it matches, or "BEQ room".
juce::String describe(const Settings&);

// The four responses at a sample rate. Message thread (takes a few tens of ms).
bool render(const Settings&, double sampleRate, juce::AudioBuffer<float>& ir, juce::String& error);

// Speaker measurements you add: text files of "frequency level" lines (REW,
// Spinorama and most CSV exports), kept in BEQ's settings folder.
juce::File speakerFolder();
juce::StringArray speakers();
bool importSpeaker(const juce::File& file, juce::String& name, juce::String& error);
// Parses a measurement: frequencies (Hz, ascending) and levels (dB).
bool parseResponse(const juce::String& text, std::vector<double>& freqs, std::vector<double>& db);

} // namespace BeqRoom
