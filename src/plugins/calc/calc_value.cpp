#include "plugins/calc/calc_value.h"

#include "core/str.h"
#include "core/types.h"

#include <gmp.h>
#include <mpfr.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

namespace {

// ceil(CALC_MAX_DIGITS * log2(10))
constexpr unsigned long MAX_BITS = 332193;

// exponents of literals saturate here, far beyond any value either representation can hold
constexpr s64 MAX_LITERAL_EXPONENT = 1000000000000000;

struct big_int final {
    mpz_t z;

    big_int() {
        mpz_init(this->z);
    }

    explicit big_int(unsigned long v) {
        mpz_init_set_ui(this->z, v);
    }

    ~big_int() {
        mpz_clear(this->z);
    }

    big_int(const big_int &) = delete;
    big_int &operator=(const big_int &) = delete;
};

// an operand of an approximate operation, rounded from an exact value where needed
struct approx_operand final {
    mpfr_t tmp;
    mpfr_srcptr ptr;

    explicit approx_operand(const calc_value &v) {
        mpfr_init2(this->tmp, CALC_PRECISION);
        if (v.exact) {
            mpfr_set_q(this->tmp, v.q, MPFR_RNDN);
            this->ptr = this->tmp;
        } else {
            this->ptr = v.f;
        }
    }

    ~approx_operand() {
        mpfr_clear(this->tmp);
    }

    approx_operand(const approx_operand &) = delete;
    approx_operand &operator=(const approx_operand &) = delete;
};

void to_approx(calc_value *v) {
    if (v->exact) {
        mpfr_set_q(v->f, v->q, MPFR_RNDN);
        v->exact = false;
    }
}

// exact values beyond the digit limit continue approximately
void fit(calc_value *v) {
    if (v->exact && (mpz_sizeinbase(mpq_numref(v->q), 10) > CALC_MAX_DIGITS ||
                        mpz_sizeinbase(mpq_denref(v->q), 10) > CALC_MAX_DIGITS)) {
        to_approx(v);
    }
}

calc_error finish_approx(calc_value *v) {
    v->exact = false;
    if (mpfr_nan_p(v->f)) {
        return calc_error::domain;
    }
    if (mpfr_inf_p(v->f)) {
        return calc_error::overflow;
    }
    return calc_error::none;
}

void set_exact_z(calc_value *out, mpz_srcptr z) {
    mpq_set_z(out->q, z);
    out->exact = true;
}

s32 compare_si(const calc_value &v, long n) {
    const int c = v.exact ? mpq_cmp_si(v.q, n, 1) : mpfr_cmp_si(v.f, n);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

using exact_op = void (*)(mpq_ptr, mpq_srcptr, mpq_srcptr);
using approx_op = void (*)(mpfr_ptr, mpfr_srcptr, mpfr_srcptr);

calc_error binary(calc_value *out, const calc_value &a, const calc_value &b, exact_op on_exact, approx_op on_approx) {
    if (a.exact && b.exact) {
        on_exact(out->q, a.q, b.q);
        out->exact = true;
        fit(out);
        return calc_error::none;
    }
    const approx_operand x{a};
    const approx_operand y{b};
    on_approx(out->f, x.ptr, y.ptr);
    return finish_approx(out);
}

using approx_fn = void (*)(mpfr_ptr, mpfr_srcptr);

calc_error unary_approx(calc_value *v, approx_fn fn) {
    const approx_operand x{*v};
    fn(v->f, x.ptr);
    return finish_approx(v);
}

// false when the root of v is irrational, which leaves v unchanged. odd n accepts negative values
bool exact_root(calc_value *v, unsigned long n) {
    big_int num_root;
    big_int num_rem;
    big_int den_root;
    big_int den_rem;
    mpz_rootrem(num_root.z, num_rem.z, mpq_numref(v->q), n);
    mpz_rootrem(den_root.z, den_rem.z, mpq_denref(v->q), n);
    if (mpz_sgn(num_rem.z) != 0 || mpz_sgn(den_rem.z) != 0) {
        return false;
    }
    // the roots of coprime integers stay coprime
    mpq_set_num(v->q, num_root.z);
    mpq_set_den(v->q, den_root.z);
    return true;
}

calc_error pow_integer(calc_value *out, const calc_value &base, const mpz_t exponent) {
    big_int n;
    mpz_set(n.z, exponent);
    const s32 sign = calc_sign(base);
    if (sign == 0 && mpz_sgn(n.z) < 0) {
        return calc_error::zero_negative_power;
    }

    if (base.exact) {
        if (mpz_sgn(n.z) == 0) {
            calc_set_si(out, 1); // 0^0 included
            return calc_error::none;
        }
        if (sign == 0) {
            calc_set_si(out, 0);
            return calc_error::none;
        }
        if (mpz_cmpabs_ui(mpq_numref(base.q), 1) == 0 && mpz_cmp_ui(mpq_denref(base.q), 1) == 0) {
            calc_set_si(out, sign < 0 && mpz_odd_p(n.z) ? -1 : 1);
            return calc_error::none;
        }

        big_int k;
        mpz_abs(k.z, n.z);
        const std::size_t bits = std::max(mpz_sizeinbase(mpq_numref(base.q), 2), mpz_sizeinbase(mpq_denref(base.q), 2));
        // bits - 1 bounds log2 of the larger part from below, and fit catches what this lets pass
        if (mpz_fits_ulong_p(k.z) && mpz_get_ui(k.z) <= MAX_BITS / (bits - 1)) {
            const unsigned long power = mpz_get_ui(k.z);
            big_int num;
            big_int den;
            mpz_pow_ui(num.z, mpq_numref(base.q), power);
            mpz_pow_ui(den.z, mpq_denref(base.q), power);
            mpq_set_num(out->q, num.z);
            mpq_set_den(out->q, den.z);
            if (mpz_sgn(n.z) < 0) {
                mpq_inv(out->q, out->q);
            }
            out->exact = true;
            fit(out);
            return calc_error::none;
        }
    }

    const approx_operand b{base};
    mpfr_pow_z(out->f, b.ptr, n.z, MPFR_RNDN);
    return finish_approx(out);
}

std::string mpz_text(mpz_srcptr z, int radix) {
    std::string out(mpz_sizeinbase(z, radix) + 2, '\0');
    mpz_get_str(out.data(), radix, z);
    out.resize(std::strlen(out.c_str()));
    return out;
}

std::string long_text(long v) {
    char buffer[24];
    const std::to_chars_result r = std::to_chars(buffer, buffer + sizeof(buffer), v);
    return std::string{buffer, r.ptr};
}

// digits d1 d2 ... stand for d1.d2... * 10^e
std::string format_digits(bool negative, std::string digits, long e) {
    while (digits.size() > 1 && digits.back() == '0') {
        digits.pop_back();
    }
    if (digits == "0") {
        return "0";
    }
    std::string out = negative ? "-" : "";
    if (e < -10 || e > 49) {
        out += digits[0];
        if (digits.size() > 1) {
            out += '.';
            out.append(digits, 1);
        }
        out += 'e';
        out += long_text(e);
        return out;
    }
    if (e < 0) {
        out += "0.";
        out.append(static_cast<std::size_t>(-e - 1), '0');
        out += digits;
        return out;
    }
    const std::size_t int_len = static_cast<std::size_t>(e) + 1;
    if (digits.size() <= int_len) {
        out += digits;
        out.append(int_len - digits.size(), '0');
        return out;
    }
    out.append(digits, 0, int_len);
    out += '.';
    out.append(digits, int_len);
    return out;
}

// sign of n - d * 10^e for positive n and d
int compare_scaled(mpz_srcptr n, mpz_srcptr d, long e) {
    big_int scaled;
    if (e >= 0) {
        mpz_ui_pow_ui(scaled.z, 10, static_cast<unsigned long>(e));
        mpz_mul(scaled.z, scaled.z, d);
        return mpz_cmp(n, scaled.z);
    }
    mpz_ui_pow_ui(scaled.z, 10, static_cast<unsigned long>(-e));
    mpz_mul(scaled.z, scaled.z, n);
    return mpz_cmp(scaled.z, d);
}

std::string exact_rounded_text(const calc_value &v) {
    if (mpq_sgn(v.q) == 0) {
        return "0";
    }
    big_int n;
    mpz_abs(n.z, mpq_numref(v.q));
    mpz_srcptr d = mpq_denref(v.q);

    // 10^e <= n/d < 10^(e+1), starting from the digit count estimate
    long e = static_cast<long>(mpz_sizeinbase(n.z, 10)) - static_cast<long>(mpz_sizeinbase(d, 10));
    while (compare_scaled(n.z, d, e) < 0) {
        --e;
    }
    while (compare_scaled(n.z, d, e + 1) >= 0) {
        ++e;
    }

    const long shift = CALC_SIGNIFICANT_DIGITS - 1 - e;
    big_int scale;
    big_int num;
    big_int den;
    mpz_ui_pow_ui(scale.z, 10, static_cast<unsigned long>(shift >= 0 ? shift : -shift));
    if (shift >= 0) {
        mpz_mul(num.z, n.z, scale.z);
        mpz_set(den.z, d);
    } else {
        mpz_set(num.z, n.z);
        mpz_mul(den.z, d, scale.z);
    }
    big_int q;
    big_int r;
    mpz_tdiv_qr(q.z, r.z, num.z, den.z);
    mpz_mul_2exp(r.z, r.z, 1);
    if (mpz_cmp(r.z, den.z) >= 0) {
        mpz_add_ui(q.z, q.z, 1);
    }
    std::string digits = mpz_text(q.z, 10);
    if (digits.size() > static_cast<std::size_t>(CALC_SIGNIFICANT_DIGITS)) {
        // rounded up to the next power of ten
        digits.pop_back();
        ++e;
    }
    return format_digits(mpq_sgn(v.q) < 0, std::move(digits), e);
}

// false for a non-terminating expansion. places is the number of decimal places otherwise
bool terminating_places(const calc_value &v, mp_bitcnt_t *places) {
    if (!v.exact) {
        return false;
    }
    big_int rest;
    const big_int two{2};
    const big_int five{5};
    const mp_bitcnt_t twos = mpz_remove(rest.z, mpq_denref(v.q), two.z);
    const mp_bitcnt_t fives = mpz_remove(rest.z, rest.z, five.z);
    *places = std::max(twos, fives);
    return mpz_cmp_ui(rest.z, 1) == 0;
}

} // namespace

calc_value::calc_value() {
    mpq_init(this->q);
    mpfr_init2(this->f, CALC_PRECISION);
    mpfr_set_zero(this->f, 1);
}

calc_value::~calc_value() {
    mpfr_clear(this->f);
    mpq_clear(this->q);
}

void calc_copy(calc_value *out, const calc_value &v) {
    if (out == &v) {
        return;
    }
    out->exact = v.exact;
    if (v.exact) {
        mpq_set(out->q, v.q);
    } else {
        mpfr_set(out->f, v.f, MPFR_RNDN);
    }
}

void calc_set_si(calc_value *out, long v) {
    mpq_set_si(out->q, v, 1);
    out->exact = true;
}

bool calc_set_decimal(calc_value *out, std::string_view literal, calc_error *error) {
    *error = calc_error::none;
    std::string mantissa;
    s64 fraction_digits = 0;
    std::size_t i = 0;
    while (i < literal.size() && str_ascii_digit(literal[i])) {
        mantissa += literal[i++];
    }
    if (i < literal.size() && literal[i] == '.') {
        ++i;
        if (i == literal.size() || !str_ascii_digit(literal[i])) {
            return false;
        }
        while (i < literal.size() && str_ascii_digit(literal[i])) {
            mantissa += literal[i++];
            ++fraction_digits;
        }
    }
    if (mantissa.empty()) {
        return false;
    }

    s64 exponent = 0;
    if (i < literal.size() && literal[i] == 'e') {
        ++i;
        bool negative = false;
        if (i < literal.size() && (literal[i] == '+' || literal[i] == '-')) {
            negative = literal[i++] == '-';
        }
        if (i == literal.size() || !str_ascii_digit(literal[i])) {
            return false;
        }
        while (i < literal.size() && str_ascii_digit(literal[i])) {
            exponent = std::min(exponent * 10 + (literal[i++] - '0'), MAX_LITERAL_EXPONENT);
        }
        if (negative) {
            exponent = -exponent;
        }
    }
    if (i != literal.size()) {
        return false;
    }

    const std::size_t first = mantissa.find_first_not_of('0');
    if (first == std::string::npos) {
        calc_set_si(out, 0);
        return true;
    }
    mantissa.erase(0, first);
    const s64 scale = exponent - fraction_digits;
    const s64 max_digits = static_cast<s64>(CALC_MAX_DIGITS);
    if (scale >= 0 ? static_cast<s64>(mantissa.size()) + scale > max_digits : -scale > max_digits) {
        const std::string text{literal};
        mpfr_strtofr(out->f, text.c_str(), nullptr, 10, MPFR_RNDN);
        *error = finish_approx(out);
        return true;
    }

    big_int m;
    big_int power;
    mpz_set_str(m.z, mantissa.c_str(), 10);
    mpz_ui_pow_ui(power.z, 10, static_cast<unsigned long>(scale >= 0 ? scale : -scale));
    if (scale >= 0) {
        mpz_mul(m.z, m.z, power.z);
        set_exact_z(out, m.z);
        return true;
    }
    mpq_set_num(out->q, m.z);
    mpq_set_den(out->q, power.z);
    mpq_canonicalize(out->q);
    out->exact = true;
    return true;
}

bool calc_set_integer(calc_value *out, std::string_view digits, int radix) {
    if (digits.empty()) {
        return false;
    }
    for (const char c : digits) {
        s32 d = -1;
        if (str_ascii_digit(c)) {
            d = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            d = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            d = c - 'A' + 10;
        }
        if (d < 0 || d >= radix) {
            return false;
        }
    }
    const std::string text{digits};
    big_int z;
    mpz_set_str(z.z, text.c_str(), radix);
    set_exact_z(out, z.z);
    fit(out);
    return true;
}

void calc_set_pi(calc_value *out) {
    mpfr_const_pi(out->f, MPFR_RNDN);
    out->exact = false;
}

void calc_set_e(calc_value *out) {
    mpfr_set_ui(out->f, 1, MPFR_RNDN);
    mpfr_exp(out->f, out->f, MPFR_RNDN);
    out->exact = false;
}

calc_error calc_add(calc_value *out, const calc_value &a, const calc_value &b) {
    return binary(
        out, a, b,
        +[](mpq_ptr r, mpq_srcptr x, mpq_srcptr y) {
            mpq_add(r, x, y);
        },
        +[](mpfr_ptr r, mpfr_srcptr x, mpfr_srcptr y) {
            mpfr_add(r, x, y, MPFR_RNDN);
        });
}

calc_error calc_sub(calc_value *out, const calc_value &a, const calc_value &b) {
    return binary(
        out, a, b,
        +[](mpq_ptr r, mpq_srcptr x, mpq_srcptr y) {
            mpq_sub(r, x, y);
        },
        +[](mpfr_ptr r, mpfr_srcptr x, mpfr_srcptr y) {
            mpfr_sub(r, x, y, MPFR_RNDN);
        });
}

calc_error calc_mul(calc_value *out, const calc_value &a, const calc_value &b) {
    return binary(
        out, a, b,
        +[](mpq_ptr r, mpq_srcptr x, mpq_srcptr y) {
            mpq_mul(r, x, y);
        },
        +[](mpfr_ptr r, mpfr_srcptr x, mpfr_srcptr y) {
            mpfr_mul(r, x, y, MPFR_RNDN);
        });
}

calc_error calc_div(calc_value *out, const calc_value &a, const calc_value &b) {
    if (calc_sign(b) == 0) {
        return calc_error::division_by_zero;
    }
    return binary(
        out, a, b,
        +[](mpq_ptr r, mpq_srcptr x, mpq_srcptr y) {
            mpq_div(r, x, y);
        },
        +[](mpfr_ptr r, mpfr_srcptr x, mpfr_srcptr y) {
            mpfr_div(r, x, y, MPFR_RNDN);
        });
}

calc_error calc_pow(calc_value *out, const calc_value &base, const calc_value &exponent) {
    if (exponent.exact && mpz_cmp_ui(mpq_denref(exponent.q), 1) == 0) {
        return pow_integer(out, base, mpq_numref(exponent.q));
    }
    const s32 base_sign = calc_sign(base);
    if (base_sign == 0 && calc_sign(exponent) < 0) {
        return calc_error::zero_negative_power;
    }
    const approx_operand b{base};
    const approx_operand e{exponent};
    // an approximate exponent may still hold an integer, which a negative base accepts
    if (base_sign < 0 && !mpfr_integer_p(e.ptr)) {
        return calc_error::negative_base;
    }
    mpfr_pow(out->f, b.ptr, e.ptr, MPFR_RNDN);
    return finish_approx(out);
}

void calc_neg(calc_value *v) {
    if (v->exact) {
        mpq_neg(v->q, v->q);
    } else {
        mpfr_neg(v->f, v->f, MPFR_RNDN);
    }
}

calc_error calc_apply(calc_function fn, calc_value *v) {
    switch (fn) {
        case calc_function::abs:
            if (v->exact) {
                mpq_abs(v->q, v->q);
                return calc_error::none;
            }
            mpfr_abs(v->f, v->f, MPFR_RNDN);
            return calc_error::none;
        case calc_function::floor:
        case calc_function::ceil:
        case calc_function::round: {
            if (!v->exact) {
                if (fn == calc_function::floor) {
                    mpfr_floor(v->f, v->f);
                } else if (fn == calc_function::ceil) {
                    mpfr_ceil(v->f, v->f);
                } else {
                    mpfr_round(v->f, v->f); // halves away from zero
                }
                return calc_error::none;
            }
            big_int r;
            if (fn == calc_function::floor) {
                mpz_fdiv_q(r.z, mpq_numref(v->q), mpq_denref(v->q));
            } else if (fn == calc_function::ceil) {
                mpz_cdiv_q(r.z, mpq_numref(v->q), mpq_denref(v->q));
            } else {
                // floor((2|n| + d) / 2d) rounds |n|/d with halves up
                big_int twice;
                big_int t;
                mpz_abs(t.z, mpq_numref(v->q));
                mpz_mul_2exp(t.z, t.z, 1);
                mpz_add(t.z, t.z, mpq_denref(v->q));
                mpz_mul_2exp(twice.z, mpq_denref(v->q), 1);
                mpz_fdiv_q(r.z, t.z, twice.z);
                if (mpq_sgn(v->q) < 0) {
                    mpz_neg(r.z, r.z);
                }
            }
            set_exact_z(v, r.z);
            return calc_error::none;
        }
        case calc_function::sqrt:
            if (calc_sign(*v) < 0) {
                return calc_error::domain;
            }
            if (v->exact && exact_root(v, 2)) {
                return calc_error::none;
            }
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_sqrt(r, x, MPFR_RNDN);
                });
        case calc_function::cbrt:
            if (v->exact && exact_root(v, 3)) {
                return calc_error::none;
            }
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_cbrt(r, x, MPFR_RNDN);
                });
        case calc_function::exp:
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_exp(r, x, MPFR_RNDN);
                });
        case calc_function::ln:
            if (calc_sign(*v) <= 0) {
                return calc_error::domain;
            }
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_log(r, x, MPFR_RNDN);
                });
        case calc_function::log:
            if (calc_sign(*v) <= 0) {
                return calc_error::domain;
            }
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_log10(r, x, MPFR_RNDN);
                });
        case calc_function::sin:
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_sin(r, x, MPFR_RNDN);
                });
        case calc_function::cos:
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_cos(r, x, MPFR_RNDN);
                });
        case calc_function::tan:
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_tan(r, x, MPFR_RNDN);
                });
        case calc_function::asin:
        case calc_function::acos:
            if (compare_si(*v, 1) > 0 || compare_si(*v, -1) < 0) {
                return calc_error::domain;
            }
            if (fn == calc_function::asin) {
                return unary_approx(
                    v, +[](mpfr_ptr r, mpfr_srcptr x) {
                        mpfr_asin(r, x, MPFR_RNDN);
                    });
            }
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_acos(r, x, MPFR_RNDN);
                });
        case calc_function::atan:
            return unary_approx(
                v, +[](mpfr_ptr r, mpfr_srcptr x) {
                    mpfr_atan(r, x, MPFR_RNDN);
                });
        default:
            return calc_error::domain; // corrupted function id
    }
}

s32 calc_sign(const calc_value &v) {
    const int s = v.exact ? mpq_sgn(v.q) : mpfr_sgn(v.f);
    return s < 0 ? -1 : (s > 0 ? 1 : 0);
}

bool calc_is_integer(const calc_value &v) {
    return v.exact && mpz_cmp_ui(mpq_denref(v.q), 1) == 0;
}

bool calc_terminates(const calc_value &v) {
    mp_bitcnt_t places = 0;
    return terminating_places(v, &places);
}

std::string calc_exact_text(const calc_value &v) {
    mp_bitcnt_t places = 0;
    if (!terminating_places(v, &places)) {
        return mpz_text(mpq_numref(v.q), 10) + "/" + mpz_text(mpq_denref(v.q), 10);
    }
    big_int scaled;
    mpz_ui_pow_ui(scaled.z, 10, places);
    mpz_mul(scaled.z, scaled.z, mpq_numref(v.q));
    mpz_divexact(scaled.z, scaled.z, mpq_denref(v.q));
    const bool negative = mpz_sgn(scaled.z) < 0;
    mpz_abs(scaled.z, scaled.z);
    std::string digits = mpz_text(scaled.z, 10);
    if (places > 0) {
        if (digits.size() <= places) {
            digits.insert(0, places + 1 - digits.size(), '0');
        }
        digits.insert(digits.size() - places, 1, '.');
        while (digits.back() == '0') {
            digits.pop_back();
        }
        if (digits.back() == '.') {
            digits.pop_back();
        }
    }
    return negative ? "-" + digits : digits;
}

std::string calc_rounded_text(const calc_value &v) {
    if (v.exact) {
        return exact_rounded_text(v);
    }
    if (mpfr_zero_p(v.f)) {
        return "0";
    }
    mpfr_exp_t e = 0;
    char *raw = mpfr_get_str(nullptr, &e, 10, CALC_SIGNIFICANT_DIGITS, v.f, MPFR_RNDN);
    if (raw == nullptr) {
        return "0";
    }
    std::string digits{raw};
    mpfr_free_str(raw);
    const bool negative = !digits.empty() && digits[0] == '-';
    if (negative) {
        digits.erase(0, 1);
    }
    return format_digits(negative, std::move(digits), static_cast<long>(e) - 1);
}

std::string calc_base_text(const calc_value &v, int radix) {
    std::string text = mpz_text(mpq_numref(v.q), radix);
    std::string_view prefix;
    switch (radix) {
        case 16:
            prefix = "0x";
            break;
        case 8:
            prefix = "0o";
            break;
        case 2:
            prefix = "0b";
            break;
        default:
            break;
    }
    text.insert(text[0] == '-' ? 1 : 0, prefix);
    return text;
}

void calc_settle(calc_value *v) {
    if (v->exact && calc_exact_text(*v).size() > CALC_MAX_EXACT_TEXT) {
        to_approx(v);
    }
}
