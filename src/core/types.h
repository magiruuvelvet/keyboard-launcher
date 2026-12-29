#pragma once

#include <stdint.h>

#ifdef __cplusplus
#include <utility>
#endif

typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

typedef float f32;
typedef double f64;

typedef intptr_t sword;
typedef uintptr_t uword;

// C23 onward supports static_assert
#if defined(__cplusplus) || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L)
static_assert(sizeof(f32) == 4 && sizeof(f64) == 8);
#endif

#ifdef __cplusplus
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
#endif
