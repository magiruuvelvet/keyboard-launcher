#pragma once

#include "core/types.h"

#include <gmp.h>
#include <mpfr.h>

#include <cstddef>
#include <string>
#include <string_view>

// no float, double or long double anywhere in this plugin, and no GMP or MPFR call that converts
// from or to them: every result comes from integer limbs only

constexpr mpfr_prec_t CALC_PRECISION = 256;

// per numerator or denominator of an exact value, beyond which it continues approximately
constexpr std::size_t CALC_MAX_DIGITS = 100000;

// a final exact value whose text exceeds this continues approximately, which keeps titles,
// completions and base texts far below KBL_MAX_STR_LEN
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

// an exact rational in q, or an approximation in f. the unused one keeps an unspecified value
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
// literal is digits with an optional '.' fraction and an optional 'e' exponent, as lexed by the
// parser. false for anything else. a literal beyond the digit limit is read approximately
bool calc_set_decimal(calc_value *out, std::string_view literal, calc_error *error);
// digits in radix 2, 8 or 16, ASCII case-insensitive. false for an empty or invalid digit string
bool calc_set_integer(calc_value *out, std::string_view digits, int radix);
void calc_set_pi(calc_value *out);
void calc_set_e(calc_value *out);

// out may be one of the operands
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

// the exact decimal of a terminating value, otherwise the reduced fraction. exact values only
std::string calc_exact_text(const calc_value &v);
// correctly rounded to CALC_SIGNIFICANT_DIGITS, positional from 1e-10 up to below 1e50
std::string calc_rounded_text(const calc_value &v);
// the literal prefix and lowercase digits, an exact integer in radix 2, 8, 10 or 16
std::string calc_base_text(const calc_value &v, int radix);
// moves a final exact value whose exact text exceeds CALC_MAX_EXACT_TEXT to its approximation
void calc_settle(calc_value *v);
