# OpenAM-AlphaJuno2 Architecture

`OpenAM-AlphaJuno2` is a clean-room, cycle-timed C++20 emulator of the **1985 Roland Alpha Juno-2 (JU-2)** hybrid polyphonic synthesizer paired with a collapsible **Roland PG-300** hardware programmer. All hardware and firmware facts were derived directly from the Roland JU-2 Service Notes (Jan. 1986), the Roland PG-300 Service Notes (Feb. 1986), and clean-room disassembly of the 16 KB `v2.5U` EPROM (`IC24`, `CRC32=13B9E68E`).

## Layering

1. **`alphajuno2_core` (`src/Aj2Params.h`, `src/hw/*`)** — pure C++20 static library with zero JUCE or OS dependencies, `-ffp-contract=off`, `-fPIC`, and RT-safe (zero heap allocations on the render path).
2. **Audio Processor (`src/PluginProcessor.{h,cpp}`)** — wraps both the live `Aj2Board` (when a user-supplied 16 KB EPROM is loaded) and `Aj2StandaloneEngine` (zero-ROM cold boot). Uses `suite::TripleBuffer<Aj2UiSnapshotPod>` and `suite::SpscRing<UiCmd, 256>` so the UI timer never locks `boardMutex_`. `processBlock` uses `std::try_to_lock` and clears `midiMessages` on miss. `renderPreviewWav()` runs on an isolated offline `Aj2StandaloneEngine` instance without touching live state.
3. **Suite Layer (`src/suite/*`, `cmake/OpenAMSuite.cmake`)** — shared `OpenAM-*` utilities (adopted verbatim from `OpenAM-JX8P`), providing `PatchBankManager`, `PatchBrowserComponent`, `ExtendedSettings`, `ExtendedSettingsDialog`, `MidiCcMapping` (strict 3-item `Lock Param` / `CC Assignment` / `Value` menu), `StateUndoManager`, `AbCompareSlots`, `SafetyLimiter`, `MidiOutFramer`, and `LastSessionState`.
4. **Editor & 2.5D Renderer (`src/PluginEditor.{h,cpp}`, `src/ui/*`)** — one-time anisotropic GGX studio-lit chassis bake (`Aj2Look::bakeChassisBase`) and PG-300 shell bake (`Aj2Look::bakePg300Shell`) cached per physical pixel scale factor, plus cached CPU dual-Kawase additive bloom (`offsets 1, 2, 4, 8`) on a half-resolution emissive-only mask (`DualKawaseBloom`). All `BitmapData`-accessed `juce::Image`s use `juce::SoftwareImageType()` for Windows Direct2D safety, with zero `OpenGLContext` attached. Silkscreen and 5×8 LCD dots are drawn crisp after the additive halo at device resolution.

## Intel 8032 CPU & Clocking (`IC19`)

- Master crystal `X1 = 12.0 MHz` shared by `IC19` (Intel 8032, **1.0 MHz machine cycles**), `IC5` (`MB87123` DCO), `IC18` (gate array `MB62H195`), and `IC26` (keyscan gate array `63H149`).
- **UART:** `SCON=0x50`, `TMOD=0x21`, `TH1=0xFF`, `PCON.7=0` -> `1,000,000 / 32 = 31,250 bps` MIDI.
- **256-byte IRAM:** `0x00..0x7F` direct/indirect plus `0x80..0xFF` indirect-only (cleared at `0x0054`; hosts the `INT0` key-event ring `0xB8..0xC7`, UART TX ring `0x9C..0xB7`, and voice/EG tables `0xC8..0xFF`), with full 8-bit `SP`.
- **Timers & Scratchpad:** Neither Timer 0 nor Timer 2 triggers interrupts (`TR0`/`TR2` remain cleared). `TH0`/`TL0` and 8032 Timer 2 SFRs (`T2CON` `0xC8` incl. bit `T2CON.1` = `0xC9`, `RCAP2L` `0xCA`, `RCAP2H` `0xCB`, `TL2` `0xCC`, `TH2` `0xCD`) are used as scratchpad and flags. Exact `kCycles[256]` timing governs the main-loop `DJNZ` / `MUL AB` EG, LFO, and S&H refresh cadence.
- **Interrupts & Port 1:**
  - `INT0` (`0x0003`, level-triggered `IT0=0`, immediate `IE0` clear when raised): drains 2-byte key events from `0x517C`/`0x517D`.
  - `INT1` (`0x0013 -> 0x1000`, falling-edge `IT1=1`, gated on `IE.2`): reads `P1.6` for Alpha Dial quadrature direction (`0=CW`, `1=CCW`).
  - `P1` active-low inputs: `P1.0` PRESET, `P1.1` MEMORY, `P1.2` CARTRIDGE, `P1.3` PEDAL SW, `P1.4` PEDAL HOLD, `P1.5` MEMORY PROTECT (`0=ON`), `P1.6` ENCODER DIR, `P1.7` CARTRIDGE SENS (`0=inserted`).
- Reserved opcode `0xA5` increments `illegalCount` (verified `0` on real ROM execution).

## Verified XDATA Memory Map

| Address Range | IC / Function | Details |
| :--- | :--- | :--- |
| `0x5000..0x517F` | `IC26` Keyscan / Velocity | `0x5000..0x50FF` velocity LUT (copied from ROM `0x3619`); `0x517C` key index (`midi - 36`); `0x517D` vel + note-on; `0x517F` control (`0x08`/`0x09`). |
| `0x6000..0x67FF` | `IC25` 2 KB SRAM | `0x6000..0x67BF` = 64 Memory tones × 31 B; `0x67E0..0x67ED` = function RAM (default from ROM `0x3172`, `0x67E1=0x00` enables MIDI EXCL, `0x67E6=0x6B` calibrates `A4 = 440 Hz` instead of Japan default `0x80 = 442 Hz`). |
| `0x8000..0x8008` | `IC18` LCD Burst (`LM16155B`) | `0x8000` command (`RS=0`); `0x8001..0x8008` data (`RS=1`) when `(val & 0x80) == 0` (pure-command routine `0x1793` pads with `cmd \| 0x80` to suppress `LCE`). Split-DDRAM `16×1` for stock ROMs (`0x00..0x07` + `0x40..0x47`), contiguous `16×1` for `v2.5 OLED mod`, with full `0x18`/`0x1C` `shiftOffset` and CGRAM (`0x40`). |
| `0x9000..0x90FF` | 12-bit DAC + 2× `NJU7302` S&H | `mux = DPL >> 4`, `dac12 = ((DPL & 0x0F) << 8) \| A` (verified linear `0x000..0xFFF`). Ch `0..5` VCF A..F; `6` RES; `7` VCA LVL (inverted `~level & 0x7F`); `8..13` VCA A..F; `14` VOL (max `0xBE8` = `3048`); `15` Chorus LFO. |
| `0xA000` | 4×8 Switch Matrix | Active-low scan rows: `0xFE` BANK 1..8, `0xFD` NUMBER 1..8, `0xFB` DOWN/NORM/TUNE/MIDI/PARAM/VALUE/NAME/WRITE, `0xF7` PORTA/CHORD/KEY TRANS/DATA TRANS/MOD RATE/MOD DEPTH/BRILLIANCE/ENV TIME. |
| `0xB000` | `IC8` Serial ADC | Polled channels for bender, modulation, aftertouch, and expression pedal, plus bender-polarity sequence. |
| `0xC000..0xC00F` | `IC5` `MB87123` 6-Voice DCO | `0xC000..0xC00B` = 6 × 16-bit big-endian phase increments (`12.0 MHz / 2^27 = 0.089406967 Hz/LSB`); `0xC00C` PWM width (`p14 << 1` when `PWM RATE == 0`); `0xC00D` reset; `0xC00E` `[7:5]=SUB, [4:2]=SAW, [1:0]=PULSE`; `0xC00F` `[5:4]=DCO_RNG, [3:2]=SUB_LVL, [1:0]=NOISE_LVL`. |
| `0xD000` | `IC13` (`74LS273`) Latch | `Q0` OCT LED (complementary DOWN/NORM), `Q1` KEY TRANS LED, `Q2` PORTA LED, `Q3` CHORD MEM LED (all active-low), `Q4` CHORUS SW, `Q5..Q6` HPF step, `Q7` bender polarity clock. |
| `0xE000..0xE7FF` | Virtual `M-64C` 2 KB Cartridge | Writable when inserted and unprotected; `0xE7FF` invert-and-read-back probe triggers `Cart. Protected `. |

## Hybrid / Analog Silicon Path (`Aj2Analog` & `BbdChorus`)

- **`MB87123` 6-Voice DCO:** Anti-aliased PolyBLEP simultaneously mixable Pulse (`0..3`, incl. PWM from `0xC00C`), Sawtooth (`0..5`, incl. PWM-modulated/chopped sawtooth waves), Sub-oscillator (`0..5` across −1/−2 octaves, level `0..3`), LFSR Noise (`0..3`), and 4 octave ranges (`4', 8', 16', 32'`).
- **6× `IR3R05` 4-Pole VCF + VCA:** 24 dB/oct zero-delay-feedback OTA ladder (`kRes <= 3.84`, matching factory non-self-oscillation) with subtle per-voice component spread, plus dual-CV VCA (`LINE` = VCA EG, `EXPO` = VCA level + pre-chorus companding CV).
- **Global Post-Sum 4-Step HPF (`IC2` 4052 + `IC3` 4570):** Step `0` = bass boost low-shelf (`+7.12 dB` at DC, pole `218.1 Hz`, zero `495.1 Hz`), `1` = flat, `2` = 1-pole HPF at `236.36 Hz` (`0.015 µF` into `47 kΩ || 1 MΩ`), `3` = 1-pole HPF at `754.35 Hz` (`0.0047 µF` into `47 kΩ || 1 MΩ`).
- **Dual `MN3009` + Dual `MN3101` Stereo BBD Chorus (`7616114000`):** Two 256-half-stage clocked BBD delay lines driven anti-phase (0°/180°) from DAC ch 15 (`CHR LFO`), with adaptive 4×/2×/1× oversampling, boxcar staircase readout, pre-BBD LPF (`R19`/`C16` plus `IC5a` Sallen-Key: `7319 Hz` Q `1.11` and `15.8 kHz`, then `R44`/`C32` `8.84 kHz`), post-BBD LPF (`IC4a` Sallen-Key `8877 Hz` Q `1.80` plus `26.1 kHz`, `IC3a` `10.26` and `11.11 kHz` poles), 1-pole `102.97 Hz` wet HPF, VCA-based companding (matching the `IR3R05`/`M5241L` topology, no NE571), and clickless bypass across `44.1 / 48 / 88.2 / 96 kHz`.

## Recognized EPROM Images (BYOR)

| Revision | Size | Internal String (`0x3FE8`) | CRC32 | SHA-256 | LCD Addressing |
| :--- | :---: | :--- | :---: | :--- | :--- |
| `v2.5U` (`IC24`) | 16,384 B | `Ver 4.3  2.12 86` | `13B9E68E` | `b548d6b2f201b77d493a78a72e4cd0ad401d938fbe3039fdd9de323dd648daf1` | Split `16×1` |
| `v2.4` (`IC24`) | 16,384 B | `Ver 4.2 12.21 85` | `BFEDDA17` | `9841078b463ef76cf3da988131fd7bd254b902269bf9764e5f8c161f8f10648d` | Split `16×1` |
| `v2.5 OLED mod` | 16,384 B | `Ver 4.3  2.12 86` (38-B patch) | `1BCA5BC6` | `be253622959eec8a85e0d68f9a79f96c497f6a93edc1295f09d66b1ba25b77fc` | Contiguous `16×1` |
