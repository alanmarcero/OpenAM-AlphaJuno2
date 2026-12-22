# OpenAM-AlphaJuno2 Pre-Bundled Presets

This directory contains **1,284 verified, MIDI-legal Roland Alpha Juno / MKS-50 SysEx (`.syx`) tone presets** formatted as canonical Roland Bulk Dump (`BLD`, opcode `0x37`, model `0x23`, format `0x20`, group `0x01`) for immediate zero-ROM standalone playback and initialization of the M-64C Cartridge and Memory banks.

> **License Notice:** Source code in this repository and `Alan_M_AlphaJuno2_Bank_A.syx` (Alan Marcero's original translated bank) are licensed under the Mozilla Public License 2.0 (`LICENSE`). Third-party historical factory and community `.syx` patch data files in this `presets/` directory are **excluded from the MPL-2.0 source-code grant** and remain the property of their respective original authors and copyright holders. No Roland firmware EPROM binaries or cartridge `.rom`/`.ram` images are included or distributed here.

## Bundled SysEx Banks

| File | Bank | Tones | Size | SHA-256 | Upstream Attribution |
|---|---|---:|---:|---|---|
| `Alan_M_AlphaJuno2_Bank_A.syx` | Alan M Bank A (`C11–C88`, default) | 64 | 4,256 B | `42cf18d9a375b79be099f0cffe12a9cf619e0c7b21e2c95cdd33a3d7565b9ec8` | Alan Marcero original translated bank (56 SH-01A + 4 JP-08 + 4 Moog Phatty Rev1 patches calibrated against Roland Alpha Juno-2 EPROM v2.5U); loaded as primary default bank and seeds M-64C Cartridge on cold boot |
| `aj2_factory_preset.syx` | Factory Preset (`P11–P88`) | 64 | 4,256 B | `a31a8095b4a9a5be806880aefa8832092e811233bdfac33c42845dd4820be587` | Roland Corporation 1985 Factory Preset Bank (`FACTORYA.SYX` from LlamaMusic `MKS50_Alpha_Juno_Collection-A.zip`, `902d056b...`; `PolySynth1` .. `PolePositn` `P86` .. `Timps` `P88`) |
| `aj2_factory_memory.syx` | Factory Memory (`M11–M88`) | 64 | 4,256 B | `45f75c1f494fc0ade3344694c2baa22f6f6343bac0a49b8f47e1e9dfe12c404d` | Roland Corporation 1985 Factory Memory/RAM Bank (`FACTORYB.SYX` from LlamaMusic `MKS50_Alpha_Juno_Collection-A.zip`, `902d056b...`; includes `What the  ` at `M86`, the classic Hoover preset — the Alpha Juno 6-bit charset omits `?`) |
| `aj2_factory_alt.syx` | Factory Alt (`FACTORY2`) | 64 | 4,256 B | `aebfdeda6e28dcffc1a7bbaf7368e56ccc7f3af74c31d0a77c5ab97728e811b9` | Roland Corporation alternate factory tone bank (`FACTORY2.SYX` from LlamaMusic `MKS50_Alpha_Juno_Collection-A.zip`, `902d056b...`) |
| `aj2_mythical.syx` | Mythical Factory Bank | 64 | 4,256 B | `2fbac2330a75dbfab48d8041eb7d9816401121b4df6809e37f8e5184781035b8` | Early-production Alpha Juno sound-chart bank (`MYTHICAL.SYX` from LlamaMusic `MYTHICAL.zip`, `e58ef6c5...`) |
| `aj2_llamamusic_collection.syx` | LlamaMusic Vintage Collection | 964 | 64,106 B | `2a0d819b2ecc846ec79bdcadfc525c694008cd24d4027d1f5653032efdf68c8a` | Deduplicated community & archival Alpha Juno / MKS-50 tone banks (`6`, `7`, `8`, `9`, `ALIEN`, `BREAKAGE`, `C`–`E`, `EZBANK1`, `G`–`M`, `MIKEJUNO`, `MISC1`, `NEWBANK1`–`3`) from LlamaMusic `MKS50_Alpha_Juno_Collection-A.zip` (`902d056b...`) |

## Hygiene & Sanitization Rules
- Every SysEx payload byte between `F0` and `F7` is strictly `< 0x80` (MIDI-legal).
- Every tone uses the exact Roland 31-byte packed record + trailing `0x00` dummy byte, nibble-encoded least-significant-nibble first, with unused bits (`byte 3 bit 7` and `byte 30 bit 7` per JU-2 Service Notes p. 24) cleared to `0`.
- Blank/empty/init slots and exact synthesis-parameter duplicates (comparing all 21 parameter bytes plus the upper packing bits of bytes `21..30`) are excluded from `aj2_llamamusic_collection.syx`.
- `aj2_factory_memory.syx` seeds the editable `Memory` bank (`M11–M88`) on cold boot when no saved plugin state is present.
