# OpenAM-AlphaJuno2

An unofficial, clean-room, hardware-level C++20 / JUCE 8 emulator of the **1985 Alpha Juno-2 (JU-2)** programmable hybrid polyphonic synthesizer (expanded to **24-voice polyphony** in both zero-ROM and hardware ROM modes) with an integrated **PG-300** hardware programmer and multi-voice **Analog Unison** stage.

> **Disclaimer:** `OpenAM-AlphaJuno2` is an independent preservation and educational project unaffiliated with, endorsed by, or sponsored by any hardware manufacturer. No proprietary firmware EPROM binaries, cartridge dumps, or commercial fonts/photos are distributed in this repository.

![OpenAM-AlphaJuno2 Front Panel](docs/screenshots/preview.png)

[Install plugins with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager-releases/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Integrated PG-300 Programmer

![Integrated PG-300 Programmer and Studio Side Bay](docs/screenshots/pg300-programmer.png)

## Highlights

- **Zero-ROM Instant Play + BYOR Hardware Mode (24-Voice Polyphony):** Boots immediately with a built-in zero-ROM 24-voice Alpha Juno engine driving the exact same analog/hybrid silicon, and switches seamlessly to 4 stacked cycle-timed **Intel 8032 @ 12.0 MHz** hardware boards (`4 × 6 = 24` voices, stepping extra boards only while active) when you drop or load a 16 KB Alpha Juno-2 EPROM (`v2.5U`, `v2.4`, or `v2.5 OLED mod`).
- **Authentic Hybrid Silicon:**
  - `MB87123` anti-aliased PolyBLEP DCO (`12.0 MHz / 2^27` tuning; Pulse `0..3`, Sawtooth `0..5` including PWM-chopped sawtooth waves, Sub `0..5`, LFSR Noise `0..3`, 4 octave ranges), expanded to 24 voices.
  - 12-bit DAC + dual `NJU7302` 16-channel S&H, `IR3R05` 24 dB/oct 4-pole ZDF OTA VCF + dual-CV VCA per voice (non-self-oscillating factory calibration with subtle per-voice tolerance spread).
  - Global post-sum 4-step HPF (bass boost low-shelf, flat, `236.36 Hz`, `754.35 Hz`).
  - Dual `MN3009` + dual `MN3101` anti-phase clocked stereo BBD chorus with VCA-based companding (no NE571) and clickless bypass across `44.1 / 48 / 88.2 / 96 kHz`.
- **Full `HD44780` (`LM16155B`) 16×1 LCD:** Split-DDRAM `16×1` for stock ROMs, contiguous `16×1` auto-selected for `v2.5 OLED mod`, real `0x18`/`0x1C` display shift, CGRAM custom glyphs, and pale cyan-aqua EL backlight with additive dual-Kawase bloom.
- **Factory-Fresh UI & Exact `267:238` PG-300:** Collapsible PG-300 deck preserving true physical proportions alongside a separate Studio Side Bay (live hover readout, 7-stage `ENV` graph, triggered oscilloscope, 24-voice telemetry, and rear-panel `M-64C` / `MEMORY PROTECT` switches). All 36 PG-300 tone controls use authentic slide potentiometers (25 full-travel 100KB + 11 shorter stepped 50KB with `22485103` red-dot caps) plus `MANUAL` (no `WRITE` button).
- **Analog Unison Ensemble:** Zero-allocation 2–12 voice stereo Analog Unison stage on the upper front panel (`Classic`, `Analog 60%`, and `Analog Full` modes, `0–50 ct` detune, `0–100%` concave equal-power stereo spread, ZDF fundamental low-end Body center anchor, and per-card Vintage pitch wander & component trim via right-click on the `MODE` switch).
- **Performance Controls:** 61-key (`C2–C7`) velocity + aftertouch keybed, 25-key 1:1 QWERTY support (`Z..M` / `Q..I`), twin vertical ribbed `PITCH` & `MOD` wheels by default, plus a **Classic Bender** toggle (`useClassicBender`) in Extended Settings for the authentic 1985 `PB-14` 2-axis lever.
- **SysEx & 1,284 Pre-Bundled Tones:** Full `APR` (`0x35`), `IPR` (`0x36`), `BLD` (`0x37`), and handshake `WSF/RQF/DAT/ACK/EOF/ERR/RJC` (`0x40..0x4F`) codec supporting Alpha Juno & MKS-50 `.syx`, `.mid`, and `.zip` imports. Boots into **`Alan M Bank A`** (64 translated tones from Alan Marcero's SH-01A, JP-08, and Slim Phatty banks, also seeded into the virtual `M-64C` cartridge), alongside Factory Preset (`P11–P88`), Factory Memory (`M11–M88`, featuring `M-86 "What the"`), Factory Alt, Mythical, and the deduplicated LlamaMusic collection (see [presets/README.md](presets/README.md)).
- **Virtual `M-64C` Cartridge & Suite Features:** Writable 2 KB `M-64C` cartridge (`C11–C88`) with write-protect probe and plugin-state persistence, 3-pane Patch & Bank Browser, A/B compare, Undo/Redo, and unified 3-item right-click / Alt-click menu (`Lock Param`, `CC Assignment`, `Value`).

## Formats & Identifiers

- **Formats:** VST3, CLAP, Standalone, plus **AU** (macOS Universal `arm64;x86_64`, macOS 11.0+) and **LV2** (Linux).
- **Plugin IDs:** Manufacturer `Amrc`, Code `Aju2` (AU: `aumu Aju2 Amrc`), Bundle/CLAP ID `com.alanmarcero.openamalphajuno2`, LV2 URI `https://github.com/alanmarcero/OpenAM-AlphaJuno2`.

## Loading Your Own EPROM (BYOR)

Drag and drop a 16 KB `.bin`, `.rom`, or `.zip` onto the plugin window, click **LOAD ROM** in the top bar, or place it in any of the auto-discovered folders:

- `<Documents>/Alan Marcero/OpenAM-AlphaJuno2/ROMs/`
- `<Documents>/OpenAM-AlphaJuno2/ROMs/` (or `roms/`)
- `<Downloads>/`
- Plugin/executable folder (or `ROMs/` subfolder)
- Current working directory (or `roms/` subfolder)

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for verified CRC32/SHA-256 hashes (`v2.5U`, `v2.4`, `v2.5 OLED mod`).

## Building

Requires CMake 3.22+ and a C++20 compiler. JUCE `8.0.9` and `clap-juce-extensions` are fetched automatically unless supplied via `-DOPENAM_AJ2_JUCE_DIR` and `-DOPENAM_CLAP_DIR`.

```bash
# Core pure-C++20 library + unit tests (no ROMs or JUCE required)
cmake -S . -B build-core -DCMAKE_BUILD_TYPE=Release -DOPENAM_AJ2_BUILD_PLUGIN=OFF
cmake --build build-core -j4
ctest --test-dir build-core --output-on-failure

# Full plugin build (macOS Universal)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build -j4
```

Optional CMake flags:
- `-DOPENAM_AJ2_EMBED_ROM_PATH=/path/to/rom.bin` — optional local build-time ROM embedding (empty by default).
- `-DOPENAM_AJ2_BUILD_TESTS=ON` — build CTest targets (`test_8032`, `test_aj2_dsp`, `test_aj2_sysex`, `test_aj2_standalone`, `test_aj2_hw`).

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — CPU, XDATA bus map, analog silicon model, and ROM hashes.
- [docs/SYSEX.md](docs/SYSEX.md) — SysEx opcodes, 16-step quantization, and LCD↔SysEx LUT (`0x2288`).
- [docs/SCREENSHOTS.md](docs/SCREENSHOTS.md) — deterministic screenshot generation via `OpenAlphaJuno2Shot`.
- [presets/README.md](presets/README.md) — bundled SysEx bank attribution, SHA-256 checksums, and licensing.

## License

- Original code is licensed under **MPL-2.0** (see [LICENSE](LICENSE)).
- Reused base hardware/DSP files (`Cpu8051`, `HD44780`, `BbdChorus`) retain `SPDX-License-Identifier: MIT`.
- Embedded fonts under `fonts/` are licensed under **SIL OFL 1.1** (see `fonts/OFL-*.txt`).
- Third-party historical `.syx` banks under `presets/` are excluded from the MPL-2.0 grant (see [presets/README.md](presets/README.md)).
