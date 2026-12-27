# Screenshots & UI Verification

All screenshots under `docs/screenshots/` are generated deterministically (bit-identical across runs) by the headless `OpenAlphaJuno2Shot` utility using `juce::SoftwareImageType()` and embedded SIL OFL 1.1 fonts:

- `preview.png` (`1440×490`) — collapsed 1985 Alpha Juno-2 front panel with unified 34 px top bar, upper-bezel `UNISON` module, EL-backlit 16×1 LCD (`P-11  PolySynth1`), dual-Kawase additive bloom, twin vertical `PITCH`/`MOD` wheels, 61-key keybed, and 20 px version footer bar.
- `pg300-programmer.png` (`1440×564`) — expanded collapsible deck featuring the PG-300 programmer at its exact `267:238` aspect ratio (`579×516`) alongside the Studio Side Bay (hover readout, 7-stage `ENV` graph, triggered `4:1` oscilloscope, 24-voice silicon telemetry, and rear-panel `M-64C` / `MEMORY PROTECT` controls) and 20 px version footer bar.

## Regenerating

```bash
./build/OpenAlphaJuno2Shot_artefacts/Release/OpenAlphaJuno2Shot \
  --demo --norom --test-ui --out ./docs/screenshots
```

Pass `--rom /path/to/Alpha_Juno-2_v2.5U_IC24.BIN` instead of `--norom` to capture with a live booted 8032 EPROM.
