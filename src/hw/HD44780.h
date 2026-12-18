// SPDX-License-Identifier: MIT
// Evolved from OpenAM-TX81Z / OpenAM-TX802 HD44780 for the 16x1 Alpha Juno-2 LM16155B LCD.
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace aj2 {

class HD44780 {
public:
    static constexpr int COLS = 16;

    HD44780();

    void reset();
    void setContiguous16x1(bool contiguous) noexcept { contiguous_ = contiguous; }
    bool isContiguous16x1() const noexcept { return contiguous_; }
    void writeCommand(uint8_t cmd);
    void writeData(uint8_t data);
    uint8_t readStatus() const;
    uint8_t readData();
    int shiftOffset() const noexcept { return shiftOffset_; }

    struct Snapshot {
        std::array<uint8_t, COLS> line{};
        std::array<uint8_t, 64> cgram{};
        bool displayOn = true;
        bool cursorOn = false;
        bool blinkOn = false;
        int cursorCol = -1;

        bool operator==(const Snapshot& o) const = default;
    };

    struct State {
        std::array<uint8_t, 128> ddram{};
        std::array<uint8_t, 64> cgram{};
        uint8_t addrCounter = 0;
        uint8_t shiftOffset = 0;
        uint8_t flags = 0x05; // bit0=inc, bit1=dispShift, bit2=dispOn, bit3=curOn, bit4=blinkOn, bit5=inCgram, bit6=contiguous
    };

    State saveState() const;
    void loadState(const State& s);

    Snapshot snapshot() const;
    std::string lineString() const;
    static Snapshot fromString(const std::string& text);
    static std::array<uint8_t, 8> getGlyph(uint8_t code, const std::array<uint8_t, 64>& cgram);

private:
    std::array<uint8_t, 128> ddram_{};
    std::array<uint8_t, 64> cgram_{};
    uint8_t addrCounter_ = 0;
    int shiftOffset_ = 0;
    bool inCgram_ = false;
    bool increment_ = true;
    bool displayShift_ = false;
    bool displayOn_ = true;
    bool cursorOn_ = false;
    bool blinkOn_ = false;
    bool contiguous_ = false;
    uint8_t readBuf_ = 0;
};

} // namespace aj2
