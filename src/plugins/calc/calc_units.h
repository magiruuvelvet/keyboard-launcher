#pragma once

#include "plugins/calc/calc_value.h"

#include <span>
#include <string_view>

enum class calc_kind {
    length,
    mass,
    temperature,
    volume,
    area,
    speed,
    data_size,
    duration,
    energy,
    power,
    pressure,
    angle,
};

// a value x in this unit is (x + offset) * factor_num / factor_den in its kind's base unit, the
// factor further divided by pi where per_pi is set. all three are exact decimal literals
struct calc_unit final {
    std::string_view symbol;
    calc_kind kind;
    std::string_view name;
    std::string_view factor_num;
    std::string_view factor_den;
    std::string_view offset;
    bool per_pi;
};

struct calc_base final {
    std::string_view symbol;
    int radix;
    std::string_view name;
};

// every unit in table order, without aliases
std::span<const calc_unit> calc_units();
// a symbol or alias, matched exactly. null for anything else
const calc_unit *calc_find_unit(std::string_view symbol);
const calc_base *calc_find_base(std::string_view symbol);

calc_error calc_convert(const calc_value &v, const calc_unit &from, const calc_unit &to, calc_value *out);
