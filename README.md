# DOME — updated project

## What changed

**DomeDSP.h / DomeDSP.cpp** — two real fixes, not style nitpicks:

1. **Audio-thread heap allocation, removed.** `process()` was allocating
   two `juce::AudioBuffer`s (`trackerScratch`, the pitch-tracker scratch
   copy, and `subBuffer`, the sub-oscillator buffer) on every single
   block. Allocating memory on the audio thread is a real-time-safety
   hazard — the allocator can block or page-fault, which is exactly the
   kind of thing that causes intermittent clicks/dropouts that are
   miserable to track down later. Both buffers are now sized once in
   `prepare()` and just reused every block.
2. **Redundant curve-table rebuilds, removed.** `processBlock()` calls
   `setDrive()` / `setSubBlend()` / `setCharacter()` every block
   regardless of whether the host actually moved a parameter, and each of
   those triggered a full rebuild of the 1024-entry waveshaping curve
   table (and `setSubBlend()` was triggering it a second time via
   `updateToneFilter()`). There's now a small dirty-check cache so a block
   with unchanged parameters skips the rebuild entirely. Fold mode is
   deliberately exempt, since its per-block instability drift is supposed
   to rebuild every call.

Everything else in the DSP is unchanged. One thing I *didn't* touch, worth
knowing about: the waveshaping (Fold/Slam/the sub-oscillator's own grit)
runs at the plugin's native sample rate with no oversampling, so pushing
Drive/Sub Blend hard can alias. If that turns out to bother you on real
material, 2x oversampling around the saturation stage (`juce::dsp::Oversampling`)
is the standard fix — happy to add it, it's just a bigger change I didn't
want to make blind without being able to compile-test it first.

**PluginEditor.h / PluginEditor.cpp** — the redesign:

- Knobs are untouched except for a soft glow added to the indicator line
  itself (`drawRotarySlider`), via a few widened, near-transparent copies
  stacked behind the crisp line.
- The stock `AudioVisualiserComponent` waveform display is replaced with
  a custom `CrackedGlassScope` that paints *only* the glowing waveform
  trace and nothing else — so your background artwork's own texture
  shows straight through behind it, and the trace reads as light coming
  through the glass rather than a meter bolted on top.
- The background image now points at `BinaryData::dome_background_jpg`
  (see the note on file naming below).

**Resources/dome_background.jpg** — your uploaded artwork, extracted from
the SVG wrapper and ready to embed as BinaryData.

## Important honesty note

I can't compile this here — this sandbox has no JUCE, no VST3 SDK, no
CMake, and no internet access, so there's no way for me to produce an
actual `.vst3` binary from this chat. Everything above was reviewed and
edited by hand and is balanced/consistent, but it has **not been
compiled**. Treat it as a strong draft, not a guarantee — if Visual
Studio or GitHub Actions throws an error, paste it back to me and I'll
fix it immediately.

## How to actually get a compiled Windows VST3

### Option A — let GitHub compile it for you (recommended, no installs)
1. Create a new GitHub repo and push this whole folder to it.
2. Go to the repo's **Actions** tab — the included workflow
   (`.github/workflows/build.yml`) runs automatically on push.
3. When it finishes, open the run and download the `DOME-VST3-Windows`
   artifact — that's your real, compiled `.vst3`.

### Option B — build locally on Windows
1. Install [CMake](https://cmake.org/download/) and Visual Studio 2022
   (Community edition is fine) with the "Desktop development with C++"
   workload.
2. Open a terminal in this folder and run:
   ```
   cmake -B build -G "Visual Studio 17 2022" -A x64
   cmake --build build --config Release --target DOME_VST3
   ```
   The first configure step downloads JUCE automatically. With
   `COPY_PLUGIN_AFTER_BUILD` on (already set in CMakeLists.txt), the
   built `.vst3` is copied straight into your system's VST3 folder.

Before building, open `CMakeLists.txt` and change `COMPANY_NAME`,
`PLUGIN_MANUFACTURER_CODE`, and `PLUGIN_CODE` to your own — those are
currently placeholders.

### If you're already using a Projucer (`.jucer`) project instead
Add `Resources/dome_background.jpg` to the project via the Projucer's
"Files" panel (it'll generate the same `BinaryData::dome_background_jpg`
symbol automatically), make sure VST3 is checked in the exporter's
plugin formats, and build as normal from Visual Studio.
