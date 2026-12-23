#pragma once
#include <algorithm>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace hakios::metal::pm4 {

enum Opcode : uint8_t {
    kNop = 0x10,
    kWaitMemWrites = 0x12,
    kWaitForMe = 0x13,
    kWaitForIdle = 0x26,
    kMemWrite = 0x3d,
    kIndirectBuffer = 0x3f,
    kMemToMem = 0x73,
    kMemcpy = 0x75,
};

constexpr uint32_t oddParity(uint32_t v) {
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    v &= 0xf;
    return (~0x6996u >> v) & 1u;
}

constexpr uint32_t kType4 = 0x40000000u;
constexpr uint32_t kType7 = 0x70000000u;
constexpr uint32_t kMaxType4Count = 0x7e;
constexpr uint32_t kMaxType7Count = 0x3fff;
constexpr uint32_t kMaxIbWords = 0xfffffu;

constexpr uint32_t type4(uint32_t reg, uint32_t count) {
    return kType4 | count | oddParity(count) << 7 | (reg & 0x3ffffu) << 8 | oddParity(reg) << 27;
}

constexpr uint32_t type7(uint32_t opcode, uint32_t count) {
    return kType7 | count | oddParity(count) << 15 | (opcode & 0x7fu) << 16 | oddParity(opcode) << 23;
}

struct Header {
    enum Kind { kRegisters, kCommand, kBad } kind = kBad;
    uint32_t reg = 0;
    uint32_t opcode = 0;
    uint32_t count = 0;
};

Header decode(uint32_t word);

template <typename T>
struct Unset : std::allocator<T> {
    template <typename U> struct rebind { using other = Unset<U>; };
    template <typename U> void construct(U* p) { ::new (static_cast<void*>(p)) U; }
    template <typename U, typename... A> void construct(U* p, A&&... a) { ::new (static_cast<void*>(p)) U(std::forward<A>(a)...); }
};
struct Words : std::vector<uint32_t, Unset<uint32_t>> {
    using std::vector<uint32_t, Unset<uint32_t>>::vector;
    operator std::vector<uint32_t>() const { return std::vector<uint32_t>(begin(), end()); }
};

class Stream {
public:
    void registers(uint32_t reg, const uint32_t* values, uint32_t count) {
        if (count == 0 || count > kMaxType4Count) return manyRegisters(reg, values, count);
        ready();
        const size_t at = words_.size();
        words_.resize(at + 1 + count);
        uint32_t* out = words_.data() + at;
        *out = type4(reg, count);
        for (uint32_t i = 0; i < count; i++) out[1 + i] = values[i];
    }
    void nop(uint32_t words = 0);
    void waitForIdle();
    void waitMemWrites();
    void waitForMe();
    void memWrite(uint64_t address, const uint32_t* values, uint32_t count);
    void memcpy(uint64_t destination, uint64_t source, uint32_t words);
    void indirect(uint64_t address, uint32_t words);
    void packet(uint32_t opcode, const uint32_t* words, uint32_t count);

    void ensure(size_t extra) {
        const size_t need = words_.size() + extra;
        if (need > words_.capacity()) words_.reserve(std::max(need, std::max<size_t>(words_.capacity() * 2, 65536)));
    }
    uint32_t* appendRegion(size_t count) {
        ensure(count);
        const size_t at = words_.size();
        words_.resize(at + count);
        return words_.data() + at;
    }
    void trim(size_t size) { words_.resize(size); }
    const Words& words() const { return words_; }
    void put(size_t at, uint32_t word) { words_[at] = word; }
    size_t size() const { return words_.size(); }
    size_t capacity() const { return words_.capacity(); }
    void clear() { words_.clear(); }
    void reserve(size_t words) { words_.reserve(words); }
    Words release() {
        Words w = std::move(words_);
        words_.clear();
        return w;
    }
    void adopt(Words&& w) {
        w.clear();
        words_ = std::move(w);
    }

private:
    void manyRegisters(uint32_t reg, const uint32_t* values, uint32_t count);
    void command(uint32_t opcode, uint32_t count);
    void ready() {
        if (words_.capacity() == 0) words_.reserve(512);
    }
    void address(uint64_t a) {
        words_.push_back(uint32_t(a));
        words_.push_back(uint32_t(a >> 32));
    }
    Words words_;
};

}
