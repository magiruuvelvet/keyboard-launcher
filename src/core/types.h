#pragma once

#include <cstdint>
#include <utility>

using s8 = std::int8_t;
using s16 = std::int16_t;
using s32 = std::int32_t;
using s64 = std::int64_t;

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

using f32 = float;
using f64 = double;

using sword = std::intptr_t;
using uword = std::uintptr_t;

static_assert(sizeof(f32) == 4 && sizeof(f64) == 8);

template<typename F>
struct scope_guard final {
    F fn;

    explicit scope_guard(F &&f) : fn(std::move(f)) {}

    ~scope_guard() {
        this->fn();
    }

    scope_guard(const scope_guard &) = delete;
    scope_guard &operator=(const scope_guard &) = delete;
};
