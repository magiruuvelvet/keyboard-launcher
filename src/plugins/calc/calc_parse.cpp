#include "plugins/calc/calc_parse.h"

#include "core/str.h"
#include "core/types.h"
#include "plugins/calc/calc_value.h"

#include <cstddef>
#include <span>
#include <string_view>

namespace {

// nesting beyond this is no complete expression, which bounds the recursion on the worker's stack
constexpr u32 MAX_DEPTH = 200;

constexpr calc_name NAMES[] = {
    {"sqrt", "Square root", calc_function::sqrt, nullptr},
    {"cbrt", "Cube root", calc_function::cbrt, nullptr},
    {"abs", "Absolute value", calc_function::abs, nullptr},
    {"exp", "e raised to the argument", calc_function::exp, nullptr},
    {"ln", "Natural logarithm", calc_function::ln, nullptr},
    {"log", "Logarithm to base 10", calc_function::log, nullptr},
    {"sin", "Sine of an angle in radians", calc_function::sin, nullptr},
    {"cos", "Cosine of an angle in radians", calc_function::cos, nullptr},
    {"tan", "Tangent of an angle in radians", calc_function::tan, nullptr},
    {"asin", "Arcsine, in radians", calc_function::asin, nullptr},
    {"acos", "Arccosine, in radians", calc_function::acos, nullptr},
    {"atan", "Arctangent, in radians", calc_function::atan, nullptr},
    {"floor", "Rounds down to an integer", calc_function::floor, nullptr},
    {"ceil", "Rounds up to an integer", calc_function::ceil, nullptr},
    {"round", "Rounds to the nearest integer, halves away from zero", calc_function::round, nullptr},
    {"pi", "The ratio of a circle's circumference to its diameter", calc_function::sqrt, calc_set_pi},
    {"e", "Euler's number, the base of the natural logarithm", calc_function::sqrt, calc_set_e},
};

// evaluation stops at the first error, parsing goes on: an incomplete query yields nothing even
// when its complete part already failed
struct parser final {
    std::string_view text;
    std::size_t pos = 0;
    calc_error error = calc_error::none;
    std::string_view function;
};

bool is_lower(char c) {
    return c >= 'a' && c <= 'z';
}

bool is_hex_digit(char c) {
    return str_ascii_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

char peek(const parser &p, std::size_t ahead = 0) {
    return p.pos + ahead < p.text.size() ? p.text[p.pos + ahead] : '\0';
}

void skip_space(parser *p) {
    while (peek(*p) == ' ' || peek(*p) == '\t' || peek(*p) == '\n' || peek(*p) == '\r') {
        ++p->pos;
    }
}

bool evaluating(const parser &p) {
    return p.error == calc_error::none;
}

void note(parser *p, calc_error error, std::string_view function = {}) {
    if (p->error == calc_error::none && error != calc_error::none) {
        p->error = error;
        p->function = function;
    }
}

bool parse_expr(parser *p, calc_value *out, u32 depth);
bool parse_unary(parser *p, calc_value *out, u32 depth);

bool parse_based(parser *p, calc_value *out) {
    int radix = 16;
    switch (peek(*p, 1)) {
        case 'x':
            radix = 16;
            break;
        case 'o':
            radix = 8;
            break;
        case 'b':
            radix = 2;
            break;
        default:
            return false;
    }
    p->pos += 2;
    const std::size_t start = p->pos;
    while (is_hex_digit(peek(*p))) {
        ++p->pos;
    }
    return calc_set_integer(out, p->text.substr(start, p->pos - start), radix);
}

// "5eV" is 5 and a unit, since an exponent needs a digit after the 'e' or its sign
bool parse_number(parser *p, calc_value *out) {
    if (peek(*p) == '0' && (peek(*p, 1) == 'x' || peek(*p, 1) == 'o' || peek(*p, 1) == 'b')) {
        return parse_based(p, out);
    }
    const std::size_t start = p->pos;
    while (str_ascii_digit(peek(*p))) {
        ++p->pos;
    }
    if (peek(*p) == '.') {
        ++p->pos;
        while (str_ascii_digit(peek(*p))) {
            ++p->pos;
        }
    }
    if (peek(*p) == 'e') {
        const bool sign = peek(*p, 1) == '+' || peek(*p, 1) == '-';
        if (str_ascii_digit(peek(*p, sign ? 2 : 1))) {
            p->pos += sign ? 2 : 1;
            while (str_ascii_digit(peek(*p))) {
                ++p->pos;
            }
        }
    }
    calc_error error = calc_error::none;
    if (!calc_set_decimal(out, p->text.substr(start, p->pos - start), &error)) {
        return false;
    }
    note(p, error);
    return true;
}

bool parse_name(parser *p, calc_value *out, u32 depth) {
    const std::size_t start = p->pos;
    while (is_lower(peek(*p))) {
        ++p->pos;
    }
    const std::string_view name = p->text.substr(start, p->pos - start);
    for (const calc_name &entry : NAMES) {
        if (entry.name != name) {
            continue;
        }
        if (entry.constant != nullptr) {
            entry.constant(out);
            return true;
        }
        skip_space(p);
        if (peek(*p) != '(') {
            return false;
        }
        ++p->pos;
        if (!parse_expr(p, out, depth + 1)) {
            return false;
        }
        skip_space(p);
        if (peek(*p) != ')') {
            return false;
        }
        ++p->pos;
        if (evaluating(*p)) {
            note(p, calc_apply(entry.fn, out), entry.name);
        }
        return true;
    }
    return false;
}

bool parse_primary(parser *p, calc_value *out, u32 depth) {
    skip_space(p);
    const char c = peek(*p);
    if (c == '(') {
        ++p->pos;
        if (!parse_expr(p, out, depth + 1)) {
            return false;
        }
        skip_space(p);
        if (peek(*p) != ')') {
            return false;
        }
        ++p->pos;
        return true;
    }
    if (str_ascii_digit(c) || c == '.') {
        return parse_number(p, out);
    }
    if (is_lower(c)) {
        return parse_name(p, out, depth);
    }
    return false;
}

// '^' binds tighter than unary minus and associates to the right
bool parse_power(parser *p, calc_value *out, u32 depth) {
    if (!parse_primary(p, out, depth)) {
        return false;
    }
    skip_space(p);
    if (peek(*p) != '^') {
        return true;
    }
    ++p->pos;
    calc_value exponent;
    if (!parse_unary(p, &exponent, depth + 1)) {
        return false;
    }
    if (evaluating(*p)) {
        note(p, calc_pow(out, *out, exponent));
    }
    return true;
}

bool parse_unary(parser *p, calc_value *out, u32 depth) {
    if (depth > MAX_DEPTH) {
        return false;
    }
    skip_space(p);
    if (peek(*p) != '-') {
        return parse_power(p, out, depth);
    }
    ++p->pos;
    if (!parse_unary(p, out, depth + 1)) {
        return false;
    }
    if (evaluating(*p)) {
        calc_neg(out);
    }
    return true;
}

bool parse_term(parser *p, calc_value *out, u32 depth) {
    if (!parse_unary(p, out, depth)) {
        return false;
    }
    for (;;) {
        skip_space(p);
        const char op = peek(*p);
        if (op != '*' && op != '/') {
            return true;
        }
        ++p->pos;
        calc_value rhs;
        if (!parse_unary(p, &rhs, depth)) {
            return false;
        }
        if (evaluating(*p)) {
            note(p, op == '*' ? calc_mul(out, *out, rhs) : calc_div(out, *out, rhs));
        }
    }
}

bool parse_expr(parser *p, calc_value *out, u32 depth) {
    if (!parse_term(p, out, depth)) {
        return false;
    }
    for (;;) {
        skip_space(p);
        const char op = peek(*p);
        if (op != '+' && op != '-') {
            return true;
        }
        ++p->pos;
        calc_value rhs;
        if (!parse_term(p, &rhs, depth)) {
            return false;
        }
        if (evaluating(*p)) {
            note(p, op == '+' ? calc_add(out, *out, rhs) : calc_sub(out, *out, rhs));
        }
    }
}

} // namespace

std::span<const calc_name> calc_names() {
    return NAMES;
}

void calc_parse(std::string_view text, calc_value *out, calc_parse_result *result) {
    *result = calc_parse_result{};
    parser p;
    p.text = text;
    if (!parse_expr(&p, out, 0)) {
        return;
    }
    skip_space(&p);
    if (p.pos < text.size()) {
        // U+00B0 DEGREE SIGN, which starts °C and °F
        if (!str_ascii_alpha(text[p.pos]) && !text.substr(p.pos).starts_with("\xC2\xB0")) {
            return;
        }
        result->unit_part = text.substr(p.pos);
    }
    result->complete = true;
    result->error = p.error;
    result->function = p.function;
}
