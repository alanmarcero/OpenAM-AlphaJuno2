# OpenAM-AlphaJuno2 changes

## 0.1.9
- Added interactive MIDI Learn across all 48 parameters (including right-click/Alt-click access to `Master Tune A4` and `Portamento` directly on the main faceplate) with top-level `MIDI Learn` and `MIDI Unlearn (CC N)` context-menu actions, a floating editor learn/learned banner with Esc/click cancellation, live PG-300 learn readout, DAW transport-stop CC 120-127 learn guarding, priority CC 0-119 routing (including CC 1, CC 5, CC 7, CC 64, and CC 65) with immediate DSP and UI sync, and live CC value reflection in the Analog Unison strip.

## 0.1.8
- Restored the `PG-300` top-bar toggle button's active highlight colour and upward chevron when reopening the editor with the programmer expanded.

## 0.1.7
- Switched Windows builds to `ClangCL` (`/O2 /clang:-O3`), added `8051` direct XRAM fast-memory pointers across all 4 stacked hardware boards, added bounded audio-thread lock spin-retry, and made `getCurrentProgram` and `getProgramName` lock-free.

## 0.1.6
- Added a 20 px bottom version footer bar (`v0.1.6`) across both collapsed and expanded PG-300 editor views, cleanly clearing the 18×18 bottom-right resize grip with zero overlap on the keybed or programmer controls.

## 0.1.5
- Expanded polyphony to 24 voices in both the zero-ROM standalone engine (`Aj2StandaloneEngine` / `Aj2Analog`) and hardware ROM mode (4 stacked `Aj2Board` instances with note-ownership routing, mirrored tone/controller state, and automatic idle board sleep), preserving single-voice loudness and 6-note chord memory.
- Updated voice telemetry across the top status pill and PG-300 Studio Side Bay to track all 24 voices, and fixed Windows `HPF`/`CHORUS` status text formatting in the PG-300 oscilloscope card.
- Fixed Windows CI packaging and `pluginval` verification in `.github/workflows/build.yml` to target the explicit `Release` artefacts, verify the `x86_64-win` VST3 binary is non-empty, and propagate `pluginval` exit codes.

## 0.1.4
- Added hover tooltips across `VOLUME`, pads, alpha dial, bender, `MOD SENS`, and `PORTA TIME`, improved `75%` zoom table legibility, and prioritized the ROM preset bit in active bank display.
- Fixed the Patch Browser `Close` button callback to dismiss the overlay, stopped audition notes on close, and guarded buttons against right-click and Alt-click activation.
- Direct value entry pre-fills and parses formatted parameter text, popup menus anchor to their target controls, and resetting to default clears active MIDI CC overrides.

## 0.1.3
- Without a ROM, ENV T3 and T4 take as long as on the v2.5U firmware. At T3 = 64 and 96 the level falls halfway in 255 ms and 2.0 s (firmware 260 ms and 2.2 s); it took 125 ms and 979 ms.
- Without a ROM, the ENV T4 release ends at the v2.5U firmware's time: at T4 = 127 the output falls 60 dB in 40 s, against 39 s on the firmware.
- Without a ROM, a long ENV T3 reaches L3. At T3 = 127 the held level stopped short, 6 cents sharp at DCO ENV 127 and 26 cents high in cutoff at VCF ENV 127.
- The plugin reports a 150 s tail, which covers the longest ENV T4 release with and without a ROM (it reported 4 s), so offline bounces keep the whole release.
- With a ROM, the bank selector reads "Factory Preset (P11-P88)" while a preset plays. It read "M-64C Cartridge".
- With a ROM, a burst of PG-300 or automation edits delays a note by at most two edit messages. Each parameter waits as one entry with its latest value; 72 edits held a note back 229 ms.
- The bender range parameter reads BENDER RANGE in the host and in the PG-300 hover readout, not BENDER BENDER.
- The VCF ENV MODE switch on the PG-300 panel marks its bottom position "dyn" (velocity only), as the hardware panel does. It showed the inverted envelope mark.
- The HPF steps read 236Hz and 754Hz, the cutoffs the engine uses. They read 226Hz and 720Hz.
- The CHORUS switch shows only its ON and OFF marks, without the extra "ON/ OFF" label above it.
- A right-click or Alt-click that moves no longer fires the top bar and PG-300 panel buttons, and a right-click on PORTA opens Lock Param, CC Assignment and Value.
- The ANALOG menu has a Lock / CC / Value item for the unison model, body and vintage parameters.
- Tooltips show for the top bar, the PG-300 rear panel buttons and the patch browser. No tooltip appeared before.
- The SoftClip safety limiter passes audio below 0.70 x the ceiling unchanged.
- Portamento and Analog Unison load from a saved state as on or off. A raw host value such as 0.6 stayed in place.
- Tones 401, 696 and 697 in the bundled collection bank have new names: "Minie", "Bass Mini" and "Huss Mini".
- Extended Settings hides the controls that OpenAM-AlphaJuno2 does not use.
- The Settings Guide matches OpenAM-AlphaJuno2: one PG-300 button, no EDIT MAP outside the dialog, and the 16 KB EPROM that drag and drop loads as the ROM.
- In the Standalone app, Rec WAV records the output and the metronome clicks. Rec WAV wrote a file with no audio, and the metronome was silent.
- Standalone crash recovery reads the settings file the app writes.
- pluginval, auval and the VST3 test host no longer write the last-session file.
