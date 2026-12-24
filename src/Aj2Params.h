// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace aj2 {

constexpr int kToneParamCount = 36;

// Verified Alpha Juno-2 v2.5U ROM 0x2288 LUT: LCD menu index (0..35) -> SysEx parameter # (0..35).
constexpr std::array<uint8_t, kToneParamCount> kLcdToSysex = {
     6, 11, 12,  0, 13, 35,  3,  4,  5,  7,  8, 14,
    15,  9, 16, 17, 19,  1, 18, 20, 21, 22,  2, 23,
    10, 34, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33
};

constexpr std::array<uint8_t, kToneParamCount> kSysexToLcd = {
     3, 17, 22,  6,  7,  8,  0,  9, 10, 13, 24,  1,
     2,  4, 11, 12, 14, 15, 18, 16, 19, 20, 21, 23,
    26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 25,  5
};

enum ParamIdx : uint8_t {
    kDcoEnvMode = 0,
    kVcfEnvMode = 1,
    kVcaEnvMode = 2,
    kDcoPulse = 3,
    kDcoSaw = 4,
    kDcoSub = 5,
    kDcoRange = 6,
    kDcoSubLevel = 7,
    kDcoNoiseLevel = 8,
    kHpfFreq = 9,
    kChorusOn = 10,
    kDcoLfo = 11,
    kDcoEnv = 12,
    kDcoAfter = 13,
    kDcoPw = 14,
    kDcoPwmRate = 15,
    kVcfFreq = 16,
    kVcfRes = 17,
    kVcfLfo = 18,
    kVcfEnv = 19,
    kVcfKeyFollow = 20,
    kVcfAfter = 21,
    kVcaLevel = 22,
    kVcaAfter = 23,
    kLfoRate = 24,
    kLfoDelay = 25,
    kEnvT1 = 26,
    kEnvL1 = 27,
    kEnvT2 = 28,
    kEnvL2 = 29,
    kEnvT3 = 30,
    kEnvL3 = 31,
    kEnvT4 = 32,
    kEnvKeyFollow = 33,
    kChorusRate = 34,
    kBenderRange = 35
};

struct ParamSpec {
    uint8_t sysexIndex;
    const char* id;
    const char* shortLabel;
    const char* lcdLabel;
    const char* section;
    uint8_t uiMax;      // Max integer shown in UI / APVTS (e.g. 15 for 16-step params, 12 for bend)
    uint8_t sysexMax;   // Max SysEx byte value (120 for 16-step params, 12 for bend)
    bool is16Step;      // Wire encodes 0..15 in upper nibble of 7-bit byte (nibble << 3)
    bool isStepped50k;  // True for the 11 PG-300 50KB stepped slide pots
    uint8_t defaultUi;
};

constexpr std::array<ParamSpec, kToneParamCount> kParamSpecs {{
    {  0, "p00_dco_env_mode",  "ENV MODE",   "DCO ENV ", "DCO",     3,   3, false, true,  0 },
    {  1, "p01_vcf_env_mode",  "ENV MODE",   "VCF ENV ", "VCF",     3,   3, false, true,  2 },
    {  2, "p02_vca_env_mode",  "ENV MODE",   "VCA ENV ", "VCA",     3,   3, false, true,  2 },
    {  3, "p03_dco_pulse",     "PULSE",      "PULSE   ", "DCO",     3,   3, false, true,  3 },
    {  4, "p04_dco_saw",       "SAWTOOTH",   "SAWTOOTH", "DCO",     5,   5, false, true,  3 },
    {  5, "p05_dco_sub",       "SUB",        "SUB     ", "DCO",     5,   5, false, true,  0 },
    {  6, "p06_dco_range",     "RANGE",      "DCO RNG ", "DCO",     3,   3, false, true,  2 },
    {  7, "p07_dco_sub_lvl",   "SUB LEVEL",  "SUB LEVL", "DCO",     3,   3, false, true,  0 },
    {  8, "p08_dco_noise_lvl", "NOISE LVL",  "NOIS LVL", "DCO",     3,   3, false, true,  0 },
    {  9, "p09_hpf_freq",      "HPF",        "HPF FREQ", "VCF",     3,   3, false, true,  1 },
    { 10, "p10_chorus_on",     "ON/OFF",     "CHORUS  ", "CHORUS",  1,   1, false, true,  1 },
    { 11, "p11_dco_lfo",       "LFO",        "DCO LFO ", "DCO",   127, 127, false, false, 0 },
    { 12, "p12_dco_env",       "ENV",        "DCO ENV ", "DCO",   127, 127, false, false, 0 },
    { 13, "p13_dco_after",     "AFTER",      "DCO AFTR", "DCO",    15, 120, true,  false, 0 },
    { 14, "p14_dco_pw",        "PW/PWM",     "PW / PWM", "DCO",   127, 127, false, false, 110 },
    { 15, "p15_dco_pwm_rate",  "PWM RATE",   "PWM RATE", "DCO",   127, 127, false, false, 64 },
    { 16, "p16_vcf_freq",      "FREQ",       "VCF FREQ", "VCF",   127, 127, false, false, 77 },
    { 17, "p17_vcf_res",       "RES",        "VCF RESO", "VCF",   127, 127, false, false, 0 },
    { 18, "p18_vcf_lfo",       "LFO",        "VCF LFO ", "VCF",   127, 127, false, false, 0 },
    { 19, "p19_vcf_env",       "ENV",        "VCF ENV ", "VCF",   127, 127, false, false, 98 },
    { 20, "p20_vcf_key_foll",  "KEY FOLL",   "VCF KYBD", "VCF",    15, 120, true,  false, 10 },
    { 21, "p21_vcf_after",     "AFTER",      "VCF AFTR", "VCF",    15, 120, true,  false, 12 },
    { 22, "p22_vca_level",     "LEVEL",      "VCA LEVL", "VCA",   127, 127, false, false, 71 },
    { 23, "p23_vca_after",     "AFTER",      "VCA AFTR", "VCA",    15, 120, true,  false, 0 },
    { 24, "p24_lfo_rate",      "RATE",       "LFO RATE", "LFO",   127, 127, false, false, 87 },
    { 25, "p25_lfo_delay",     "DELAY",      "LFO DELY", "LFO",   127, 127, false, false, 46 },
    { 26, "p26_env_t1",        "T1",         "ENV T1  ", "ENV",   127, 127, false, false, 0 },
    { 27, "p27_env_l1",        "L1",         "ENV L1  ", "ENV",   127, 127, false, false, 127 },
    { 28, "p28_env_t2",        "T2",         "ENV T2  ", "ENV",   127, 127, false, false, 0 },
    { 29, "p29_env_l2",        "L2",         "ENV L2  ", "ENV",   127, 127, false, false, 122 },
    { 30, "p30_env_t3",        "T3",         "ENV T3  ", "ENV",   127, 127, false, false, 48 },
    { 31, "p31_env_l3",        "L3",         "ENV L3  ", "ENV",   127, 127, false, false, 52 },
    { 32, "p32_env_t4",        "T4",         "ENV T4  ", "ENV",   127, 127, false, false, 40 },
    { 33, "p33_env_key_foll",  "KEY FOLL",   "ENV KYBD", "ENV",    15, 120, true,  false, 1 },
    { 34, "p34_chorus_rate",   "RATE",       "CRS RATE", "CHORUS",127, 127, false, false, 80 },
    { 35, "p35_bender_range",  "RANGE",      "DCO BEND", "BENDER", 12,  12, false, false, 2 },
}};

inline uint8_t uiToSysexValue(int idx, int uiVal) noexcept {
    if (idx < 0 || idx >= kToneParamCount)
        return 0;
    const auto& sp = kParamSpecs[static_cast<size_t>(idx)];
    const int clamped = std::clamp(uiVal, 0, static_cast<int>(sp.uiMax));
    if (sp.is16Step)
        return static_cast<uint8_t>((clamped & 0x0F) << 3);
    return static_cast<uint8_t>(clamped);
}

inline int sysexToUiValue(int idx, uint8_t sysexVal) noexcept {
    if (idx < 0 || idx >= kToneParamCount)
        return 0;
    const auto& sp = kParamSpecs[static_cast<size_t>(idx)];
    const uint8_t v7 = sysexVal & 0x7F;
    if (sp.is16Step)
        return static_cast<int>((v7 >> 3) & 0x0F);
    return std::clamp(static_cast<int>(v7), 0, static_cast<int>(sp.uiMax));
}

inline uint8_t quantizeSysexValue(int idx, uint8_t rawVal) noexcept {
    return uiToSysexValue(idx, sysexToUiValue(idx, rawVal));
}

inline std::string formatParamValue(int idx, int uiVal) {
    if (idx < 0 || idx >= kToneParamCount)
        return "";
    const int v = std::clamp(uiVal, 0, static_cast<int>(kParamSpecs[static_cast<size_t>(idx)].uiMax));
    if (idx == kDcoRange) {
        static constexpr const char* kRanges[4] = { "4'", "8'", "16'", "32'" };
        return kRanges[v & 3];
    }
    if (idx == kDcoEnvMode) {
        static constexpr const char* kModes[4] = { "NORM", "INV", "N+DYN", "I+DYN" };
        return kModes[v & 3];
    }
    if (idx == kVcfEnvMode) {
        static constexpr const char* kModes[4] = { "NORM", "INV", "N+DYN", "DYN" };
        return kModes[v & 3];
    }
    if (idx == kVcaEnvMode) {
        static constexpr const char* kModes[4] = { "ENV", "GATE", "E+DYN", "G+DYN" };
        return kModes[v & 3];
    }
    if (idx == kChorusOn)
        return v != 0 ? "ON" : "OFF";
    if ((idx == kDcoPulse || idx == kDcoSaw) && v == 0)
        return "OFF";
    if (idx == kDcoPulse && v == 3)
        return "3 (PWM)";
    if (idx == kHpfFreq) {
        static constexpr const char* kHpf[4] = { "0 (BASS)", "1 (FLAT)", "2 (226Hz)", "3 (720Hz)" };
        return kHpf[v & 3];
    }
    if (idx == kBenderRange)
        return std::to_string(v) + " ST";
    return std::to_string(v);
}

inline std::string formatSlotLabel(char prefix, int index0to63) {
    const int idx = std::clamp(index0to63, 0, 63);
    std::string out(4, ' ');
    out[0] = prefix;
    out[1] = '-';
    out[2] = static_cast<char>('1' + (idx / 8));
    out[3] = static_cast<char>('1' + (idx % 8));
    return out;
}

} // namespace aj2
