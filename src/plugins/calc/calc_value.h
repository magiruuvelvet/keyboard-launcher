#pragma once

#include "core/types.h"

#include <gmp.h>
#include <mpfr.h>

#include <cstddef>
#include <string>
#include <string_view>

// no float, double or long double anywhere in this plugin

constexpr mpfr_prec_t CALC_PRECISION = 256;
constexpr std::size_t CALC_MAX_DIGITS = 100000;
constexpr std::size_t CALC_MAX_EXACT_TEXT = 10000;
constexpr int CALC_SIGNIFICANT_DIGITS = 50;

enum class calc_error {
    none,
    division_by_zero,
    zero_negative_power,
    negative_base,
    domain,
    overflow,
};

enum class calc_function {
    sqrt,
    cbrt,
    abs,
    exp,
    ln,
    log,
    sin,
    cos,
    tan,
    asin,
    acos,
    atan,
    floor,
    ceil,
    round,
};

struct calc_value final {
    bool exact = true;
    mpq_t q;
    mpfr_t f;

    calc_value();
    ~calc_value();
    calc_value(const calc_value &) = delete;
    calc_value &operator=(const calc_value &) = delete;
};

void calc_copy(calc_value *out, const calc_value &v);
void calc_set_si(calc_value *out, long v);
bool calc_set_decimal(calc_value *out, std::string_view literal, calc_error *error);
bool calc_set_integer(calc_value *out, std::string_view digits, int radix);
void calc_set_pi(calc_value *out);
void calc_set_e(calc_value *out);

calc_error calc_add(calc_value *out, const calc_value &a, const calc_value &b);
calc_error calc_sub(calc_value *out, const calc_value &a, const calc_value &b);
calc_error calc_mul(calc_value *out, const calc_value &a, const calc_value &b);
calc_error calc_div(calc_value *out, const calc_value &a, const calc_value &b);
calc_error calc_pow(calc_value *out, const calc_value &base, const calc_value &exponent);
void calc_neg(calc_value *v);
calc_error calc_apply(calc_function fn, calc_value *v);

s32 calc_sign(const calc_value &v);
bool calc_is_integer(const calc_value &v); // exact integers only
bool calc_terminates(const calc_value &v); // exact values with a finite decimal expansion

std::string calc_exact_text(const calc_value &v);
std::string calc_rounded_text(const calc_value &v);
std::string calc_base_text(const calc_value &v, int radix);
void calc_settle(calc_value *v);
