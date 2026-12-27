// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Aj2Analog.h"
#include "Aj2Rom.h"
#include "Aj2Sysex.h"
#include "ByteRing.h"
#include "Cpu8051.h"
#include "HD44780.h"
#include <array>
#include <cstdint>
#include <vector>

namespace aj2 {

struct PanelLeds {
    bool octDown = false;
    bool octNormal = true;
    bool keyTranspose = false;
    bool portamento = false;
    bool chordMemory = false;
    bool operator==(const PanelLeds& o) const = default;
};

// All 35 physical front-panel buttons of the 1985 Alpha Juno-2 (JU-2).
// 32 are on the 4x8 IC18 switch matrix (Service Notes Fig. 3); 3 are direct on CPU P1.0..P1.2.
enum class Button : uint8_t {
    // Matrix T0 (0xFE)
    Bank1 = 0, Bank2, Bank3, Bank4, Bank5, Bank6, Bank7, Bank8,
    // Matrix T1 (0xFD)
    Num1 = 8, Num2, Num3, Num4, Num5, Num6, Num7, Num8,
    // Matrix T2 (0xFB)
    OctDown = 16, OctNormal, TuneFunc, Midi, ParamSelect, Value, Name, Write,
    // Matrix T3 (0xF7)
    Portamento = 24, ChordMemory, KeyTranspose, DataTransfer, ModRate, ModDepth, Brilliance, EnvTime,
    // Direct P1.0..P1.2
    PresetGroup = 32, MemoryGroup, CartridgeGroup,
    Count = 35
};

// Cycle-timed Alpha Juno-2 digital/analog hardware board emulator.
// Intel 8032 @ 12.0 MHz XTAL (1.0 MHz Mcycles) -> IC18 gate array -> LM16155B LCD,
// MB87123 DCO, 12-bit DAC + 2x NJU7302 S&H, 6x IR3R05 VCF/VCA, 4-step HPF, dual MN3009 chorus.
class Aj2Board {
public:
    static constexpr double kCpuCycleHz = 1000000.0; // 12.0 MHz / 12
    static constexpr size_t kSramSize = 2048;
    static constexpr size_t kCartSize = 2048;

    Aj2Board();

    bool loadRom(const uint8_t* data, size_t size, RomMatch* outMatch = nullptr);
    bool isRomLoaded() const noexcept { return romLoaded_; }
    const RomMatch& romInfo() const noexcept { return romMatch_; }

    void reset(bool preserveMemory = true);
    void setSampleRate(double sr) noexcept;
    void seedMemoryBank(const std::vector<Tone>& tones);
    void seedCartridgeBank(const std::vector<Tone>& tones);
    void enableMidiExclusiveInSram() noexcept;

    // Hardware inputs
    void setButton(Button btn, bool down) noexcept;
    void stepAlphaDial(int detents) noexcept; // +CW, -CCW
    void keyscanEvent(int midiNote, int velocity) noexcept; // vel 0 = note off
    void sendMidiByte(uint8_t byte) noexcept;
    void sendMidiMessage(const uint8_t* data, size_t len) noexcept;
    int midiInQueued() const noexcept { return cpu_.uartRxQueued(); }
    void setPitchBend(float bipolar) noexcept;   // -1..+1
    void setModWheel(float norm01) noexcept;     // 0..1
    void setAftertouch(float norm01) noexcept;   // 0..1
    void setExpPedal(float norm01) noexcept;     // 0..1
    void setHoldPedal(bool down) noexcept { holdPedal_ = down; }
    void setPedalSwitch(bool down) noexcept { pedalSwitch_ = down; }
    void setMemoryProtect(bool protect) noexcept { memProtect_ = protect; }
    void setCartridgeInserted(bool inserted) noexcept { cartInserted_ = inserted; }
    void setCartridgeProtected(bool protect) noexcept { cartProtected_ = protect; }
    void setMasterVolume(float gain01) noexcept { analog_.setMasterVolume(gain01); }
    void setPortamentoTime(uint8_t val) noexcept { cpu_.setIram(0x6C, val & 0x7Fu); }
    void setModSens(uint8_t val) noexcept { cpu_.setIram(0x6D, val & 0x7Fu); }

    bool memoryProtected() const noexcept { return memProtect_; }
    bool cartridgeInserted() const noexcept { return cartInserted_; }
    bool cartridgeProtected() const noexcept { return cartProtected_; }

    // Execution
    void runCycles(int cycles);
    void runMs(double ms);
    void renderSample(float& outL, float& outR);
    bool popMidiTx(uint8_t& outByte) noexcept;

    // Inspection
    const Cpu8051& cpu() const noexcept { return cpu_; }
    const HD44780& lcd() const noexcept { return lcd_; }
    const Aj2Analog& analog() const noexcept { return analog_; }
    Aj2Analog& analog() noexcept { return analog_; }
    PanelLeds leds() const noexcept;
    Tone readEditBufferTone() const noexcept;
    uint8_t midiChannel() const noexcept { return cpu_.iram(0x6B) & 0x0F; }
    uint8_t currentPatchCode() const noexcept { return cpu_.iram(0x7B); } // bit6=preset, bits5..0=0..63
    bool isCartridgeSelected() const noexcept { return (cpu_.iram(0x29) & 0x01) != 0; }
    bool isPresetSelected() const noexcept { return (cpu_.iram(0x7B) & 0x40) != 0; }
    const std::array<uint8_t, kSramSize>& sram() const noexcept { return sram_; }
    const std::array<uint8_t, kCartSize>& cartridge() const noexcept { return cart_; }
    std::array<uint8_t, kSramSize>& sram() noexcept { return sram_; }
    std::array<uint8_t, kCartSize>& cartridge() noexcept { return cart_; }

    // Persistence (SRAM + M-64C + CPU + LCD)
    std::vector<uint8_t> saveState() const;
    bool loadState(const uint8_t* data, size_t len);
    std::vector<uint8_t> saveNvramOnly() const;
    void saveNvramToBuffer(uint8_t* dst) const noexcept;
    bool loadNvramOnly(const uint8_t* data, size_t len);

private:
    uint8_t readXdata(uint16_t addr) noexcept;
    void writeXdata(uint16_t addr, uint8_t val) noexcept;
    uint8_t readPort(int port, uint8_t latch) const noexcept;
    void updateInt0Pin() noexcept;
    void serviceDial(int cycles) noexcept;
    void initFunctionRamFromRom() noexcept;
    uint8_t sampleAdcChannel(uint8_t ch) const noexcept;

    Cpu8051 cpu_;
    HD44780 lcd_;
    Aj2Analog analog_;

    std::array<uint8_t, kRomSize> rom_{};
    bool romLoaded_ = false;
    RomMatch romMatch_{};

    std::array<uint8_t, kSramSize> sram_{};
    std::array<uint8_t, kCartSize> cart_{};
    std::array<uint8_t, 256> velLut_{};
    std::array<uint8_t, 4> keyMatrix_{}; // 4 rows x 8 cols (1 = pressed)
    uint8_t keyScanRow_ = 0xFF;
    uint8_t p1Buttons_ = 0xFF;           // bits 0..2: Preset/Memory/Cart (0 = pressed)

    struct KeyEvent {
        uint8_t keyByte = 0;
        uint8_t velByte = 0;
    };
    std::array<KeyEvent, 32> keyFifo_{};
    size_t keyHead_ = 0;
    size_t keyTail_ = 0;
    bool keyscanEnabled_ = false;
    uint8_t latchedKeyVel_ = 0;

    int dialPending_ = 0;
    int dialCooldownCycles_ = 0;
    bool dialDirHigh_ = true;

    uint8_t adcNextChan_ = 0;
    uint8_t adcResult_ = 0;
    float pitchBend_ = 0.0f;
    float modWheel_ = 0.0f;
    float aftertouch_ = 0.0f;
    float expPedal_ = 1.0f;
    bool holdPedal_ = false;
    bool pedalSwitch_ = false;
    bool memProtect_ = false;
    bool cartInserted_ = true;
    bool cartProtected_ = false;
    bool benderPolFlag_ = false;

    uint8_t latchD000_ = 0xFF;
    double sampleRate_ = 48000.0;
    double cycleAccum_ = 0.0;
    FixedByteRing<4096> midiTx_;
};

} // namespace aj2
