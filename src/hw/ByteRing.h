/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace aj2 {

// Fixed-capacity power-of-two FIFO byte ring replacing std::deque on the audio thread.
template <size_t Capacity>
class FixedByteRing {
    static_assert((Capacity & (Capacity - 1)) == 0 && Capacity >= 16, "Capacity must be a power of two >= 16");

public:
    void clear() noexcept {
        head_ = 0;
        tail_ = 0;
        count_ = 0;
    }

    size_t size() const noexcept { return count_; }
    bool empty() const noexcept { return count_ == 0; }
    static constexpr size_t capacity() noexcept { return Capacity; }

    uint8_t front() const noexcept {
        return count_ > 0 ? buf_[tail_] : uint8_t(0);
    }

    void push_back(uint8_t b) noexcept {
        if (count_ >= Capacity) return;
        buf_[head_] = b;
        head_ = (head_ + 1) & kMask;
        ++count_;
    }

    void pop_front() noexcept {
        if (count_ == 0) return;
        tail_ = (tail_ + 1) & kMask;
        --count_;
    }

private:
    static constexpr size_t kMask = Capacity - 1;
    std::array<uint8_t, Capacity> buf_{};
    size_t head_ = 0;
    size_t tail_ = 0;
    size_t count_ = 0;
};

} // namespace aj2
