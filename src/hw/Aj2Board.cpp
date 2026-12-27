// SPDX-License-Identifier: MPL-2.0
#include "Aj2Board.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aj2 {
namespace {

constexpr uint8_t kStateMagic[4] = { 'A', 'J', '2', 'S' };
constexpr uint8_t kNvramMagic[4] = { 'A', 'J', '2', 'N' };
constexpr uint32_t kStateVersion = 1u;

// Factory default function RAM from JU-2 ROM 0x3172..0x317F, with MIDI EXCL enabled (byte 1 = 0x00)
// and Master Tune calibrated to 440 Hz concert pitch (byte 6 = 0x6B vs Japan default 0x80 = 442 Hz).
constexpr std::array<uint8_t, 14> kDefaultFuncRam = {
    0x70, 0x00, 0x00, 0x10, 0x14, 0x20, 0x6B, 0x02, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

} // namespace

Aj2Board::Aj2Board() {
    Cpu8051::Bus bus;
    bus.readXram = [this](uint16_t addr) { return readXdata(addr); };
    bus.writeXram = [this](uint16_t addr, uint8_t val) { writeXdata(addr, val); };
    bus.readPortPin = [this](int port, uint8_t latch) { return readPort(port, latch); };
    bus.onUartTx = [this](uint8_t b) { midiTx_.push_back(b); };
    cpu_.setBus(std::move(bus));
    cpu_.setFastXram(sram_.data(), 0x6000u, static_cast<uint16_t>(sram_.size()));
    sram_.fill(0);
    cart_.fill(0);
    std::memcpy(sram_.data() + 0x7E0u, kDefaultFuncRam.data(), kDefaultFuncRam.size());
    reset(true);
}

bool Aj2Board::loadRom(const uint8_t* data, size_t size, RomMatch* outMatch) {
    const RomMatch m = identifyAj2Rom(data, size);
    if (outMatch != nullptr)
        *outMatch = m;
    if (!m.valid)
        return false;
    std::memcpy(rom_.data(), data, kRomSize);
    romMatch_ = m;
    romLoaded_ = true;
    lcd_.setContiguous16x1(m.isOledMod);
    cpu_.loadRom(rom_.data(), kRomSize);
    reset(true);
    return true;
}

void Aj2Board::initFunctionRamFromRom() noexcept {
    if (romLoaded_) {
        std::memcpy(sram_.data() + 0x7E0u, rom_.data() + 0x3172u, kDefaultFuncRam.size());
        enableMidiExclusiveInSram();
        return;
    }
    std::memcpy(sram_.data() + 0x7E0u, kDefaultFuncRam.data(), kDefaultFuncRam.size());
}

void Aj2Board::enableMidiExclusiveInSram() noexcept {
    // 0x67E1 -> IRAM 0x28 MIDI receive filter mask (0 = receive enabled, 1 = disabled; bit 5 = EXCL).
    sram_[0x7E1u] = 0x00;
    // 0x67E6 -> IRAM 0x6E Master Tune (ROM default 0x80 = 442 Hz Japan standard; 0x6B = 440 Hz concert pitch).
    sram_[0x7E6u] = 0x6B;
}

void Aj2Board::reset(bool preserveMemory) {
    if (!preserveMemory) {
        sram_.fill(0);
        cart_.fill(0);
    }
    const bool funcValid = (sram_[0x7E0u] & 0x8Du) == 0u && sram_[0x7E2u] < 0x10u && sram_[0x7E3u] != 0u;
    if (!preserveMemory || !funcValid)
        initFunctionRamFromRom();

    keyMatrix_.fill(0);
    keyScanRow_ = 0xFF;
    p1Buttons_ = 0xFF;
    keyHead_ = keyTail_ = 0;
    keyscanEnabled_ = false;
    latchedKeyVel_ = 0;
    dialPending_ = 0;
    dialCooldownCycles_ = 0;
    dialDirHigh_ = true;
    adcNextChan_ = 0;
    adcResult_ = 0;
    latchD000_ = 0xFF;
    benderPolFlag_ = false;
    cycleAccum_ = 0.0;
    midiTx_.clear();

    lcd_.reset();
    lcd_.setContiguous16x1(romMatch_.isOledMod);
    analog_.reset();
    analog_.setUseDirectFreq(false);
    cpu_.reset();
    cpu_.setInt0Pin(true);
    cpu_.setInt1Pin(true);
}

void Aj2Board::setSampleRate(double sr) noexcept {
    sampleRate_ = std::max(8000.0, sr);
    analog_.setSampleRate(sampleRate_);
}

void Aj2Board::seedMemoryBank(const std::vector<Tone>& tones) {
    const size_t n = std::min<size_t>(tones.size(), 64u);
    for (size_t i = 0; i < n; ++i) {
        const PackedTone31 rec = packTone31(tones[i]);
        std::memcpy(sram_.data() + i * 31u, rec.data(), 31u);
    }
}

void Aj2Board::seedCartridgeBank(const std::vector<Tone>& tones) {
    const size_t n = std::min<size_t>(tones.size(), 64u);
    for (size_t i = 0; i < n; ++i) {
        const PackedTone31 rec = packTone31(tones[i]);
        std::memcpy(cart_.data() + i * 31u, rec.data(), 31u);
    }
}

void Aj2Board::setButton(Button btn, bool down) noexcept {
    const uint8_t idx = static_cast<uint8_t>(btn);
    if (idx < 32) {
        const size_t row = static_cast<size_t>(idx >> 3);
        const uint8_t mask = static_cast<uint8_t>(1u << (idx & 7));
        if (down)
            keyMatrix_[row] |= mask;
        if (!down)
            keyMatrix_[row] &= static_cast<uint8_t>(~mask);
        return;
    }
    if (idx < 35) {
        const uint8_t mask = static_cast<uint8_t>(1u << (idx - 32));
        if (down)
            p1Buttons_ &= static_cast<uint8_t>(~mask);
        if (!down)
            p1Buttons_ |= mask;
    }
}

void Aj2Board::stepAlphaDial(int detents) noexcept {
    dialPending_ = std::clamp(dialPending_ + detents, -256, 256);
}

void Aj2Board::keyscanEvent(int midiNote, int velocity) noexcept {
    // Keyscan C2 (36) -> 0 .. C7 (96) -> 60 (verified against v2.5U ROM A4=440 Hz match with MIDI).
    const int key = std::clamp(midiNote - 36, 0, 120);
    const uint8_t v = static_cast<uint8_t>(std::clamp(velocity, 0, 127));
    const size_t next = (keyHead_ + 1u) & (keyFifo_.size() - 1u);
    if (next == keyTail_)
        return;
    keyFifo_[keyHead_] = { static_cast<uint8_t>(key & 0x7F), v > 0 ? static_cast<uint8_t>(0x80u | v) : uint8_t(0) };
    keyHead_ = next;
    updateInt0Pin();
}

void Aj2Board::updateInt0Pin() noexcept {
    const bool active = keyscanEnabled_ && (keyHead_ != keyTail_);
    cpu_.setInt0Pin(!active);
}

void Aj2Board::sendMidiByte(uint8_t byte) noexcept {
    cpu_.feedUartRx(byte);
}

void Aj2Board::sendMidiMessage(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr)
        return;
    for (size_t i = 0; i < len; ++i)
        cpu_.feedUartRx(data[i]);
}

void Aj2Board::setPitchBend(float bipolar) noexcept {
    pitchBend_ = std::clamp(bipolar, -1.0f, 1.0f);
}

void Aj2Board::setModWheel(float norm01) noexcept {
    modWheel_ = std::clamp(norm01, 0.0f, 1.0f);
}

void Aj2Board::setAftertouch(float norm01) noexcept {
    aftertouch_ = std::clamp(norm01, 0.0f, 1.0f);
}

void Aj2Board::setExpPedal(float norm01) noexcept {
    expPedal_ = std::clamp(norm01, 0.0f, 1.0f);
}

uint8_t Aj2Board::sampleAdcChannel(uint8_t ch) const noexcept {
    // Pipeline verified against ROM 0x00C2..0x0214:
    // ch 0 -> read when R2=4 (Bender magnitude, idle=0x01)
    // ch 1 -> read when R2=2 (Modulation, deadzone 0x30)
    // ch 2 -> read when R2=3 (Aftertouch, deadzone 0x10)
    // ch 3 -> read when R2=0 (Exp pedal / volume, idle=0xFF)
    const uint8_t c = ch & 0x03;
    if (c == 0) {
        const float mag = std::abs(pitchBend_);
        if (mag < 0.005f)
            return 0x01;
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(mag * 254.0f)) + 1, 1, 255));
    }
    if (c == 1)
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(modWheel_ * 207.0f + 48.0f)), 0, 255));
    if (c == 2)
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(aftertouch_ * 239.0f + 16.0f)), 0, 255));
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(expPedal_ * 255.0f)), 0, 255));
}

uint8_t Aj2Board::readXdata(uint16_t addr) noexcept {
    const uint8_t hi = static_cast<uint8_t>(addr >> 12);
    if (hi == 0x5) {
        if (addr == 0x517C) {
            if (keyHead_ == keyTail_)
                return 0x00;
            const KeyEvent ev = keyFifo_[keyTail_];
            latchedKeyVel_ = ev.velByte;
            return ev.keyByte;
        }
        if (addr == 0x517D) {
            if (keyHead_ != keyTail_)
                keyTail_ = (keyTail_ + 1u) & (keyFifo_.size() - 1u);
            updateInt0Pin();
            return latchedKeyVel_;
        }
        return 0x00;
    }
    if (hi == 0x6)
        return sram_[addr & 0x7FFu];
    if (hi == 0xA) {
        uint8_t pressed = 0;
        for (size_t r = 0; r < 4u; ++r) {
            if ((keyScanRow_ & static_cast<uint8_t>(1u << r)) == 0u)
                pressed |= keyMatrix_[r];
        }
        return static_cast<uint8_t>(~pressed);
    }
    if (hi == 0xB)
        return adcResult_;
    if (hi == 0xE)
        return cartInserted_ ? cart_[addr & 0x7FFu] : 0xFF;
    return 0xFF;
}

void Aj2Board::writeXdata(uint16_t addr, uint8_t val) noexcept {
    const uint8_t hi = static_cast<uint8_t>(addr >> 12);
    if (hi == 0x5) {
        if (addr < 0x5100) {
            velLut_[addr & 0xFFu] = val;
            return;
        }
        if (addr == 0x517F) {
            keyscanEnabled_ = (val & 0x01) == 0;
            updateInt0Pin();
        }
        return;
    }
    if (hi == 0x6) {
        sram_[addr & 0x7FFu] = val;
        return;
    }
    if (hi == 0x8) {
        const uint8_t lo = static_cast<uint8_t>(addr & 0xFFu);
        if (lo == 0x00) {
            lcd_.writeCommand(val);
            return;
        }
        // IC18 serial buffer suppresses LCE strobe when D7=1 on data slots (used by 0x1793 command pad).
        if (lo >= 0x01 && lo <= 0x08 && (val & 0x80u) == 0u)
            lcd_.writeData(val);
        return;
    }
    if (hi == 0x9) {
        analog_.writeDac(static_cast<uint8_t>(addr & 0xFFu), val);
        return;
    }
    if (hi == 0xA) {
        keyScanRow_ = val;
        return;
    }
    if (hi == 0xB) {
        if (benderPolFlag_ && adcNextChan_ == 0x03) {
            adcResult_ = (pitchBend_ >= 0.0f) ? 0x04 : 0x00;
            benderPolFlag_ = false;
            adcNextChan_ = val;
            return;
        }
        adcResult_ = sampleAdcChannel(val);
        adcNextChan_ = val;
        if (val == 0x03 && std::abs(pitchBend_) >= 0.005f)
            benderPolFlag_ = true;
        return;
    }
    if (hi == 0xC) {
        analog_.writeDcoReg(static_cast<uint8_t>(addr & 0x0Fu), val);
        return;
    }
    if (hi == 0xD) {
        latchD000_ = val;
        analog_.writeLatch(val);
        return;
    }
    if (hi == 0xE && cartInserted_ && !cartProtected_)
        cart_[addr & 0x7FFu] = val;
}

uint8_t Aj2Board::readPort(int port, uint8_t /*latch*/) const noexcept {
    if (port != 1)
        return 0xFF;
    uint8_t v = static_cast<uint8_t>(0xF8u | (p1Buttons_ & 0x07u));
    if (pedalSwitch_) v &= static_cast<uint8_t>(~0x08u);
    if (holdPedal_) v &= static_cast<uint8_t>(~0x10u);
    if (memProtect_) v &= static_cast<uint8_t>(~0x20u);
    if (!dialDirHigh_) v &= static_cast<uint8_t>(~0x40u);
    if (cartInserted_) v &= static_cast<uint8_t>(~0x80u);
    return v;
}

void Aj2Board::serviceDial(int cycles) noexcept {
    if (dialCooldownCycles_ > 0) {
        dialCooldownCycles_ = std::max(0, dialCooldownCycles_ - cycles);
        if (dialCooldownCycles_ <= 1000)
            cpu_.setInt1Pin(true);
        return;
    }
    if (dialPending_ == 0)
        return;
    if ((cpu_.ie() & 0x04u) == 0u)
        return;
    // Service Notes Fig. 6: CW -> P1.6=0 on INT1 falling edge; CCW -> P1.6=1.
    const bool cw = dialPending_ > 0;
    dialDirHigh_ = !cw;
    dialPending_ += cw ? -1 : 1;
    cpu_.setInt1Pin(true);
    cpu_.setInt1Pin(false);
    dialCooldownCycles_ = 2500;
}

void Aj2Board::runCycles(int cycles) {
    if (!romLoaded_ || cycles <= 0)
        return;
    int rem = cycles;
    while (rem > 0) {
        const int chunk = std::min(rem, 512);
        serviceDial(chunk);
        const int ran = cpu_.runCycles(chunk);
        rem -= ran;
    }
}

void Aj2Board::runMs(double ms) {
    if (ms <= 0.0)
        return;
    runCycles(static_cast<int>(std::ceil(ms * kCpuCycleHz * 0.001)));
}

void Aj2Board::renderSample(float& outL, float& outR) {
    if (!romLoaded_) {
        outL = outR = 0.0f;
        return;
    }
    cycleAccum_ += kCpuCycleHz / sampleRate_;
    const int todo = static_cast<int>(cycleAccum_);
    if (todo > 0) {
        cycleAccum_ -= static_cast<double>(todo);
        serviceDial(todo);
        const int ran = cpu_.runCycles(todo);
        cycleAccum_ -= static_cast<double>(ran - todo);
    }
    analog_.renderSample(outL, outR);
}

bool Aj2Board::popMidiTx(uint8_t& outByte) noexcept {
    if (midiTx_.empty())
        return false;
    outByte = midiTx_.front();
    midiTx_.pop_front();
    return true;
}

PanelLeds Aj2Board::leds() const noexcept {
    PanelLeds l;
    const bool octDown = (latchD000_ & 0x01u) == 0u;
    l.octDown = octDown;
    l.octNormal = !octDown;
    l.keyTranspose = (latchD000_ & 0x02u) == 0u;
    l.portamento = (latchD000_ & 0x04u) == 0u;
    l.chordMemory = (latchD000_ & 0x08u) == 0u;
    return l;
}

Tone Aj2Board::readEditBufferTone() const noexcept {
    Tone t;
    const auto r = [&](uint8_t a) -> uint8_t { return cpu_.iram(a); };
    t.params[kDcoEnvMode] = static_cast<uint8_t>((r(0x2F) >> 4) & 3u);
    t.params[kVcfEnvMode] = static_cast<uint8_t>((r(0x2F) >> 2) & 3u);
    t.params[kVcaEnvMode] = static_cast<uint8_t>(r(0x2F) & 3u);
    t.params[kDcoPulse] = static_cast<uint8_t>(r(0x30) & 3u);
    t.params[kDcoSaw] = std::min<uint8_t>(5, static_cast<uint8_t>((r(0x30) >> 2) & 7u));
    t.params[kDcoSub] = std::min<uint8_t>(5, static_cast<uint8_t>((r(0x30) >> 5) & 7u));
    t.params[kDcoRange] = static_cast<uint8_t>((r(0x31) >> 4) & 3u);
    t.params[kDcoSubLevel] = static_cast<uint8_t>((r(0x31) >> 2) & 3u);
    t.params[kDcoNoiseLevel] = static_cast<uint8_t>(r(0x31) & 3u);
    t.params[kHpfFreq] = static_cast<uint8_t>((r(0x31) >> 6) & 3u);
    t.params[kChorusOn] = static_cast<uint8_t>((r(0x2F) >> 6) & 1u);
    t.params[kDcoLfo] = r(0x36) & 0x7F;
    t.params[kDcoEnv] = r(0x37) & 0x7F;
    t.params[kDcoAfter] = static_cast<uint8_t>((r(0x33) & 0xF0u) >> 1);
    t.params[kDcoPw] = r(0x38) & 0x7F;
    t.params[kDcoPwmRate] = r(0x39) & 0x7F;
    t.params[kVcfFreq] = r(0x3A) & 0x7F;
    t.params[kVcfRes] = r(0x3B) & 0x7F;
    t.params[kVcfLfo] = r(0x3D) & 0x7F;
    t.params[kVcfEnv] = r(0x3C) & 0x7F;
    t.params[kVcfKeyFollow] = static_cast<uint8_t>((r(0x33) & 0x0Fu) << 3);
    t.params[kVcfAfter] = static_cast<uint8_t>((r(0x34) & 0xF0u) >> 1);
    t.params[kVcaLevel] = r(0x3E) & 0x7F;
    t.params[kVcaAfter] = static_cast<uint8_t>((r(0x34) & 0x0Fu) << 3);
    t.params[kLfoRate] = r(0x3F) & 0x7F;
    t.params[kLfoDelay] = r(0x40) & 0x7F;
    t.params[kEnvT1] = r(0x41) & 0x7F;
    t.params[kEnvL1] = r(0x42) & 0x7F;
    t.params[kEnvT2] = r(0x43) & 0x7F;
    t.params[kEnvL2] = r(0x44) & 0x7F;
    t.params[kEnvT3] = r(0x45) & 0x7F;
    t.params[kEnvL3] = r(0x46) & 0x7F;
    t.params[kEnvT4] = r(0x47) & 0x7F;
    t.params[kEnvKeyFollow] = static_cast<uint8_t>((r(0x35) & 0xF0u) >> 1);
    t.params[kChorusRate] = r(0x32) & 0x7F;
    t.params[kBenderRange] = std::min<uint8_t>(12, static_cast<uint8_t>(r(0x35) & 0x0Fu));
    for (size_t i = 0; i < 10u; ++i)
        t.nameIdx[i] = r(static_cast<uint8_t>(0x48u + i)) & 0x3F;
    t.modSens = r(0x6D) & 0x7F;
    t.portaTime = r(0x6C) & 0x7F;
    return t;
}

void Aj2Board::saveNvramToBuffer(uint8_t* dst) const noexcept {
    std::memcpy(dst, kNvramMagic, 4u);
    std::memcpy(dst + 4u, &kStateVersion, 4u);
    std::memcpy(dst + 8u, sram_.data(), kSramSize);
    std::memcpy(dst + 8u + kSramSize, cart_.data(), kCartSize);
}

std::vector<uint8_t> Aj2Board::saveNvramOnly() const {
    std::vector<uint8_t> out(8u + kSramSize + kCartSize);
    saveNvramToBuffer(out.data());
    return out;
}

bool Aj2Board::loadNvramOnly(const uint8_t* data, size_t len) {
    if (data == nullptr || len != 8u + kSramSize + kCartSize)
        return false;
    if (std::memcmp(data, kNvramMagic, 4u) != 0)
        return false;
    uint32_t ver = 0;
    std::memcpy(&ver, data + 4u, 4u);
    if (ver != kStateVersion)
        return false;
    std::memcpy(sram_.data(), data + 8u, kSramSize);
    std::memcpy(cart_.data(), data + 8u + kSramSize, kCartSize);
    return true;
}

std::vector<uint8_t> Aj2Board::saveState() const {
    const Cpu8051::State cs = cpu_.saveState();
    const HD44780::State ls = lcd_.saveState();
    const size_t total = 12u + kSramSize + kCartSize + sizeof(cs) + sizeof(ls);
    std::vector<uint8_t> out(total);
    size_t p = 0;
    std::memcpy(out.data() + p, kStateMagic, 4u); p += 4u;
    std::memcpy(out.data() + p, &kStateVersion, 4u); p += 4u;
    out[p++] = latchD000_;
    out[p++] = static_cast<uint8_t>((cartInserted_ ? 1 : 0) | (cartProtected_ ? 2 : 0) | (memProtect_ ? 4 : 0));
    out[p++] = keyscanEnabled_ ? 1 : 0;
    out[p++] = romMatch_.isOledMod ? 1 : 0;
    std::memcpy(out.data() + p, sram_.data(), kSramSize); p += kSramSize;
    std::memcpy(out.data() + p, cart_.data(), kCartSize); p += kCartSize;
    std::memcpy(out.data() + p, &cs, sizeof(cs)); p += sizeof(cs);
    std::memcpy(out.data() + p, &ls, sizeof(ls));
    return out;
}

bool Aj2Board::loadState(const uint8_t* data, size_t len) {
    const size_t expected = 12u + kSramSize + kCartSize + sizeof(Cpu8051::State) + sizeof(HD44780::State);
    if (data == nullptr || len != expected)
        return false;
    if (std::memcmp(data, kStateMagic, 4u) != 0)
        return false;
    uint32_t ver = 0;
    std::memcpy(&ver, data + 4u, 4u);
    if (ver != kStateVersion)
        return false;
    size_t p = 8u;
    latchD000_ = data[p++];
    const uint8_t flags = data[p++];
    cartInserted_ = (flags & 1u) != 0u;
    cartProtected_ = (flags & 2u) != 0u;
    memProtect_ = (flags & 4u) != 0u;
    keyscanEnabled_ = data[p++] != 0u;
    const bool savedOled = data[p++] != 0u;
    std::memcpy(sram_.data(), data + p, kSramSize); p += kSramSize;
    std::memcpy(cart_.data(), data + p, kCartSize); p += kCartSize;
    Cpu8051::State cs{};
    HD44780::State ls{};
    std::memcpy(&cs, data + p, sizeof(cs)); p += sizeof(cs);
    std::memcpy(&ls, data + p, sizeof(ls));
    if (romLoaded_) {
        cpu_.loadState(cs);
        lcd_.loadState(ls);
        lcd_.setContiguous16x1(romMatch_.isOledMod || savedOled);
        analog_.writeLatch(latchD000_);
    }
    return true;
}

} // namespace aj2
