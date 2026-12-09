# RI-SYNC

RI-SYNC 1.2.0 is a compact HeavenChord VST3 insert effect (560 x 530 editor) that creates a reverse-reverb rise from captured channel audio or an imported WAV/AIFF/FLAC/MP3 file. The default rise length is half a bar and the default post-rise tail is extra short. The icon-only tail selector offers long, short, extra-short, and no-tail choices. Press **Listen** while the DAW is playing to capture a passage; pausing playback renders the rise and automatically starts its preview. Use **PLAY/STOP** to preview or stop it manually, and **LOOP** to toggle preview looping. Dropping a source file onto the editor also renders automatically. Parameter and effect changes rerender the result offline. The generated clip contains only `[fade-in reverse wet reverb rise] + [selected forward reverb tail]`; the captured dry passage is never appended or mixed into the output. The waveform shows the full generated clip, including the selected tail after the rise. Dragging the waveform exports the same rendered audio used by PLAY/STOP, not the captured passage. **PHONE**, **DRIVE**, and **TREMOLO** are the available effects. The Tremolo rate control uses a horizontal slider with evenly spaced, BPM-derived beat magnets for bar, straight-note, and triplet divisions; it snaps to a nearby division and follows DAW tempo when locked. **RESET** clears captured/imported audio, the generated clip, and preview state. **RAW** shows the source, **EDIT** opens processing controls, and the **ABOUT** button shows plugin information.

The renderer feeds the captured mono/stereo source through JUCE's FreeVerb-derived algorithm with its dry path disabled, reverses a BPM-synced section of the wet tail to create the rise, then continues with a forward wet-only reverb tail. Long, short, and extra-short tails include a 0.2-second reverb release with a smooth fade-out; NO TAIL ends after the reverse swell with a click-free fade. The original source is used only as the reverb input and is excluded from the generated clip. Vocal sibilance reduction is applied only to the reverb send; Instrument mode bypasses it.

## Reference research

The [official AtmosRiser page](https://waveatmos.com/products/atmosriser) describes a reverse-reverb riser workflow with vocal sibilance cleanup, one-click rendering and DAW drag-and-drop, built-in effects, factory/user presets, and a Vox/Instrument mode. RI-SYNC uses these high-level workflow ideas, but has original code, branding, and interface assets.

## Build

Use the JUCE 8.0.8 source tree:

```powershell
cmake -S . -B build -DJUCE_DIR_LOCAL="E:\Programming\SlideBass\SlideBass\build\_deps\juce-src-recovered"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The Release VST3 bundle is written under `build\RiSync_artefacts\Release\VST3\Aetheris.vst3`. The standalone application is written under `build\RiSync_artefacts\Release\Standalone\Aetheris.exe`. Copy the VST3 module at `Contents\x86_64-win\Aetheris.vst3` to the system VST3 folder and rescan plugins in the DAW.

## macOS VST3

On a Mac with CMake, Git, and the Xcode Command Line Tools installed, run:

```bash
bash build-macos.sh
```

The script builds a universal Apple Silicon and Intel VST3 bundle for macOS 11 or later at `dist-macos/Aetheris.vst3`. Install it by copying the bundle to `~/Library/Audio/Plug-Ins/VST3/` and rescanning plugins in the DAW.

## Windows installer

Install NSIS and run the PowerShell build script from the project root:

```powershell
.\Installer\Build-Installer.ps1
```

The script builds the Release VST3, checks the bundle name and version, then creates a branded setup executable at `build\installer\Aetheris-Setup-1.2.0.exe` (the filename follows the project version). The installer places the complete `Aetheris.vst3` bundle in the shared VST3 folder, registers an uninstaller, and removes only Aetheris when uninstalled. Rescan or restart the DAW after installing.

## Activation

Each RI-SYNC release requires its own activation. Version 1.2.0 uses Product ID `com.heavencode.risync.v1.2.0`; other releases use the same ID with their own version suffix. The shared VST Activator utility generates codes from that Product ID and the plugin's Plugin Copy ID. Version-specific activation data is stored separately, and the private signing key is never included in the plugin.
