# Born To EQ The World

A headphone correction EQ plugin (VST3, Windows) for use in a DAW: a nicer
in-DAW alternative to Peace / Equalizer APO. Pick a headphone, pick a target
(Harman, oratory1990, ...), and get the same correction Peace would apply.

## Status

Step 1 (DSP core) is done. Step 2 (headphone library) is in progress.

- `src/dsp/Biquad.h`: RBJ cookbook peaking / low shelf / high shelf filters in
  double precision, Direct Form I, computed at the host sample rate. This is the
  same approach Equalizer APO uses, which is why presets should sound identical.
- `src/dsp/ParametricEq.h`: parses AutoEQ `ParametricEQ.txt` files, runs the
  filter chain with preamp, correction amount (0 to 100%) and auto preamp.
- `tests/compare_with_autoeq.py`: renders an impulse through the C++ core and
  compares it with AutoEQ's own filter maths at 44.1 to 192 kHz.
- `data/headphones.tsv`: about 27,000 profiles for 6,200 headphones. For each
  headphone you get oratory1990's own presets (used exactly as he published
  them), AutoEQ's published results for every measurement source, and extra
  targets computed with AutoEQ's optimiser (Harman with and without bass,
  oratory1990 Optimum HiFi, diffuse field and more). Each has parametric and
  127-point GraphicEQ (Wavelet-style) curves.
- `src/dsp/HeadphoneLibrary.h`: loads that file, searches headphones by name
  ("hd650" finds "Sennheiser HD 650") and lists each headphone's profiles.
- `tools/compute_targets.py`: reruns AutoEQ on the raw measurements for the
  extra targets, with the same settings AutoEQ uses for its published results.
- `tools/build_library.py`: regenerates the library from AutoEQ, OPRA and the
  extra-target results.

## Your own background

Click **Background** next to the colour dots and pick one:
Forest, five built-in ones (Sunset, Ocean, Neon, Moss, Concrete, drawn by
`tools/make_backgrounds.py`), or **Your own image...**. BEQ keeps a copy next
to `settings.xml` (in
`%APPDATA%/Born To EQ The World`) and picks its colours from it
(`src/plugin/ImageTheme.h`): an accent for a fifth colour dot, a tint for the
haze over the image, and advanced-view curve colours that stay clear of the
accent. **Forest** is the original.

## BEQ room

Click **Room** in the correction box. **BEQ room** puts two speakers in front
of you instead of the sound sitting inside your head:

- **Speakers only (crosstalk, no room)**: each speaker reaches both ears through
  measured ears (MIT KEMAR), so the far ear hears it slightly later, quieter and
  duller, as with real speakers.
- **Studio, Control room, Living room, Live room, Hall**: the same speakers in a
  room. The wall reflections each arrive from their own direction, followed by a
  reverb tail that fades at the room's decay time.
- **Room settings...**: the speaker angle (10 to 90 degrees each side), how much
  room, the room size, and a speaker. **Import speaker measurement...** takes a
  text file with a frequency (Hz) and level (dB) on each line (REW, Spinorama and
  most CSV exports); BEQ keeps a copy in `%APPDATA%\Born To EQ The World\speakers`
  and plays everything through that speaker's frequency response. It copies the
  speaker's tone, not its distortion.

- **Tone** tilts the room around 1 kHz (negative is darker, as real speakers in a
  room sound; Harman's in-room curve falls about 1 dB per octave).
- **Balance**: *Keep my headphone target's tone* (default) makes a centred sound
  come out flat, so the room adds only the speakers' place and the room to
  whatever target you use. *Natural ears* keeps the ears' own response, for a
  diffuse-field headphone target.

The room is worked out in a fraction of a second and plays by convolution, also
through Equalizer APO.

## dearVR room monitoring

Install dearVR MIX in a standard VST3 folder. Click **Room** in the correction
box and pick a scene under **dearVR room**. Choose **Off** to turn the
room off. The scene is saved with the session.

The first time a scene is used at a sample rate, BEQ records it from dearVR:
four impulse responses (left to left, left to right, right to left, right to
right) with dearVR's default speaker, ambience, focus and head settings and its
headphone compensation off. The recordings are kept in BEQ's settings folder
(`%APPDATA%\Born To EQ The World\dearVR rooms`), and from then on BEQ applies
the room by convolution without loading dearVR. The room runs before the
headphone correction and isn't affected by Bypass.

With Equalizer APO on, the standalone writes the room to APO as well (files in
`BEQ room` in APO's config folder, recorded at 44.1, 48, 88.2 and 96 kHz), so it
works system-wide on a stereo device. **Room > Copy dearVR settings list** lists
every setting dearVR exposes.

## S target

With dearVR MIX installed, the target list has an **S target** group. BEQ
copies dearVR's headphone filters (`hpc.dat`) once from
`C:\ProgramData\DearReality\dearVRMix` into its own settings folder
(`%APPDATA%\Born To EQ The World\dearVR`); nothing from dearVR is in this
repository or the builds.

- **S target**: the reference dearVR corrects its listed headphones to, worked
  out as the median of oratory1990's measurement plus dearVR's filter over every
  listed model BEQ can match. Works for any headphone.
- **S target (exact)**: dearVR's own filter for this headphone, shown only for
  headphones dearVR lists.

Sessions saved with the earlier "dearVR" names load as S target.

## Sonarworks target

Every measured headphone also gets a **Sonarworks (via MixPhones)** target: the
"Sonarworks Target" curve published on graph.mixphones.net. MixPhones' headphone
graphs use oratory1990's measurements (520 of their 521 match BEQ's copies of his
data to about 1 dB), so the target is on his rig and is used without any
conversion. BEQ builds the curve from the headphone's measurement (oratory1990's
when there is one) to the target, smoothed like the S target, as a 127-point
GraphicEQ. Only the target curve is in BEQ (`src/plugin/SonarworksTarget.cpp`),
none of MixPhones' measurements.

## Mono, folding and the pop-out spectrum

**Mono** in the correction box (also a host parameter, and the **Mono** button
in the Chrome mixer) plays (L + R) / 2 on both sides, before the room and the
correction. In the standalone with Equalizer APO on, it is written to APO too.
**Correction** above the graph (when Advanced is off) shows or hides the
correction curve on the graph; the sound doesn't change. Hidden, the dotted
My EQ curve goes too, so the graph is empty apart from the analyser.
While you drag a point (on the graph or the pop-out spectrum), the other
points hide until you let go; they stay on. **Alt- or Ctrl-click** a point and
hold to hear only that filter: the sound goes through a band pass at its
frequency and width (a low or high pass for a shelf) until you let go, and
follows the point if you drag it. The band you hear is shaded on the graph,
with its range written above it. In the standalone with Equalizer APO, APO
plays it the same way.
**Controls ▴** above the graph folds the info and correction boxes away so the
graph or spectrum fills the window. The pop-out spectrum has **EQ shown/hidden**
to hide the My EQ curve drawn over it.

## Build and test

```
cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
```

Requires Python 3 with numpy and scipy for the test.

## Data

Headphone presets come from [AutoEQ](https://github.com/jaakkopasanen/AutoEq)
(MIT licence) and oratory1990's own presets via
[OPRA](https://github.com/opra-project/OPRA) (CC BY-SA 4.0). See
`data/ATTRIBUTION.md`.
