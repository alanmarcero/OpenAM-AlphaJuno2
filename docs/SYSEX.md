# OpenAM-AlphaJuno2 SysEx & Data Format Specification

All frames use Roland Manufacturer ID `0x41` and Alpha Juno / MKS-50 Model ID `0x23`. Tone messages use Format `0x20` and Group `0x01`. Identical Roland MKS-50 tone `.syx` files (`0x23 20 01`) are accepted directly, and `.mid` (SMF) and `.zip` (16 MB cap) containers are supported on import.

## Message Types

1. **`APR` (`0x35`, All Parameters, no checksum):**
   ```
   F0 41 35 <ch> 23 20 01 <36 params> [10 name bytes] [p36 MOD SENS] [p37 PORTA TIME] F7
   ```
   - `44 B` (parameters only), `54 B` (parameters + 10-byte 6-bit name), or `56 B` (with trailing `0x2E..0x2F` -> IRAM `0x6D` `MOD SENS` and `0x6C` `PORTA TIME`, matching `v2.5U` `0x20D3..0x20D8`).
2. **`IPR` (`0x36`, Individual Parameter, no checksum):**
   ```
   F0 41 36 <ch> 23 20 01 <param> <value> ... F7
   ```
   - Supports one or more `<param> <value>` pairs (used for live PG-300 edits in ROM mode).
3. **`BLD` (`0x37`, Bulk Dump, no checksum):**
   ```
   F0 41 37 <ch> 23 20 01 00 <pp> <N * 64 LS-nibble-first bytes> F7
   ```
   - Each 32-byte tone block consists of the 31-byte packed RAM/ROM record plus 1 dummy `0x00` byte, encoded as 64 4-bit nibbles (low nibble first). All pre-bundled banks under `presets/` are stored in canonical MIDI-legal `BLD` format.
4. **Handshake Bulk Transfer (`0x40..0x4F`):**
   - `WSF` (`0x40`), `RQF` (`0x41`), `DAT` (`0x42`, 256 nibble bytes + 7-bit Roland checksum where `(sum(data) + checksum) & 0x7F == 0`), `ACK` (`0x43`), `EOF` (`0x45`), `ERR` (`0x4E`), `RJC` (`0x4F`).
   - *(Note: neither the Alpha Juno-2 nor the MKS-50 uses opcode `0x34`.)*

## Value Quantization

- **Five 16-step parameters** (`p13 DCO AFTER`, `p20 VCF KEY FOLLOW`, `p21 VCF AFTER`, `p23 VCA AFTER`, `p33 ENV KEY FOLLOW`): wire-encoded as `0..127` quantized to 16 steps (`val >> 3` on receive, `nibble << 3` on transmit: `0, 8, 16, ..., 120`).
- **`p35 BENDER RANGE`:** raw `0..12` semitones.
- **6-bit name charset** (ROM `0x3441`):
  ```
  ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -
  ```
  *(Note: `?` is not present in the 6-bit charset, so the classic Hoover preset at `M-86` is named `"What the  "`.)*

## Parameter Map (SysEx `#` vs. LCD Menu `#`)

The LCD menu order differs from SysEx numbering (verified from the `v2.5U` `MOVC` LUT at `0x2288`):

```
LCD 00..35 -> SysEx #:
6, 11, 12, 0, 13, 35, 3, 4, 5, 7, 8, 14,
15, 9, 16, 17, 19, 1, 18, 20, 21, 22, 2, 23,
10, 34, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33
```

| SysEx `#` | LCD `#` | Parameter | Range (UI) | Wire Encoding |
| :---: | :---: | :--- | :---: | :--- |
| 0 | 3 | DCO ENV MODE | 0..3 | `0..3` |
| 1 | 17 | VCF ENV MODE | 0..3 | `0..3` |
| 2 | 22 | VCA ENV MODE | 0..3 | `0..3` |
| 3 | 6 | DCO PULSE | 0..3 | `0..3` |
| 4 | 7 | DCO SAWTOOTH | 0..5 | `0..5` |
| 5 | 8 | DCO SUB | 0..5 | `0..5` |
| 6 | 0 | DCO RANGE | 0..3 (`4'..32'`) | `0..3` |
| 7 | 9 | DCO SUB LEVEL | 0..3 | `0..3` |
| 8 | 10 | DCO NOISE LEVEL | 0..3 | `0..3` |
| 9 | 13 | HPF FREQ | 0..3 | `0..3` |
| 10 | 24 | CHORUS ON/OFF | 0..1 | `0..1` |
| 11 | 1 | DCO LFO | 0..127 | `0..127` |
| 12 | 2 | DCO ENV | 0..127 | `0..127` |
| 13 | 4 | DCO AFTER | 0..15 | `nibble << 3` (`0..120`) |
| 14 | 11 | DCO PW/PWM | 0..127 | `0..127` |
| 15 | 12 | DCO PWM RATE | 0..127 | `0..127` |
| 16 | 14 | VCF FREQ | 0..127 | `0..127` |
| 17 | 15 | VCF RES | 0..127 | `0..127` |
| 18 | 18 | VCF LFO | 0..127 | `0..127` |
| 19 | 16 | VCF ENV | 0..127 | `0..127` |
| 20 | 19 | VCF KEY FOLLOW | 0..15 | `nibble << 3` (`0..120`) |
| 21 | 20 | VCF AFTER | 0..15 | `nibble << 3` (`0..120`) |
| 22 | 21 | VCA LEVEL | 0..127 | `0..127` |
| 23 | 23 | VCA AFTER | 0..15 | `nibble << 3` (`0..120`) |
| 24 | 26 | LFO RATE | 0..127 | `0..127` |
| 25 | 27 | LFO DELAY | 0..127 | `0..127` |
| 26 | 28 | ENV T1 | 0..127 | `0..127` |
| 27 | 29 | ENV L1 | 0..127 | `0..127` |
| 28 | 30 | ENV T2 | 0..127 | `0..127` |
| 29 | 31 | ENV L2 | 0..127 | `0..127` |
| 30 | 32 | ENV T3 | 0..127 | `0..127` |
| 31 | 33 | ENV L3 | 0..127 | `0..127` |
| 32 | 34 | ENV T4 | 0..127 | `0..127` |
| 33 | 35 | ENV KEY FOLLOW | 0..15 | `nibble << 3` (`0..120`) |
| 34 | 25 | CHORUS RATE | 0..127 | `0..127` |
| 35 | 5 | BENDER RANGE | 0..12 | `0..12` |

## Packed 31-Byte ROM/RAM Record

Internal Preset ROM (`0x3800..0x3FBF`), Memory SRAM (`0x6000..0x67BF`), and `M-64C` Cartridge RAM (`0xE000..0xE7FF`) store 64 tones of 31 bytes each (`packTone31` / `unpackTone31` in `src/hw/Aj2Sysex.cpp`). Bytes `21..30` hold the 10 6-bit name character indices in bits `5..0`, with bits `7..6` carrying the remaining packed parameter bits.
