#include "plugins/calc/calc_units.h"

#include "plugins/calc/calc_value.h"

#include <span>
#include <string_view>

namespace {

using enum calc_kind;

constexpr calc_unit UNITS[] = {
    {"nm", length, "nanometer", "1e-9", "1", "0", false},
    {"um", length, "micrometer", "0.000001", "1", "0", false},
    {"mm", length, "millimeter", "0.001", "1", "0", false},
    {"cm", length, "centimeter", "0.01", "1", "0", false},
    {"m", length, "meter", "1", "1", "0", false},
    {"km", length, "kilometer", "1000", "1", "0", false},
    {"in", length, "inch", "0.0254", "1", "0", false},
    {"ft", length, "foot", "0.3048", "1", "0", false},
    {"yd", length, "yard", "0.9144", "1", "0", false},
    {"mi", length, "mile", "1609.344", "1", "0", false},
    {"nmi", length, "nautical mile", "1852", "1", "0", false},
    {"au", length, "astronomical unit", "149597870700", "1", "0", false},
    {"ly", length, "light-year", "9460730472580800", "1", "0", false},
    {"pc", length, "parsec", "96939420213600000", "1", "0", true}, // (96939420213600000 / π) m

    {"ug", mass, "microgram", "1e-9", "1", "0", false},
    {"mg", mass, "milligram", "0.000001", "1", "0", false},
    {"g", mass, "gram", "0.001", "1", "0", false},
    {"kg", mass, "kilogram", "1", "1", "0", false},
    {"t", mass, "tonne", "1000", "1", "0", false},
    {"oz", mass, "ounce", "0.028349523125", "1", "0", false},
    {"lb", mass, "pound", "0.45359237", "1", "0", false},
    {"st", mass, "stone", "6.35029318", "1", "0", false},

    {"K", temperature, "kelvin", "1", "1", "0", false},
    {"C", temperature, "degree Celsius", "1", "1", "273.15", false},
    {"F", temperature, "degree Fahrenheit", "5", "9", "459.67", false},

    {"ul", volume, "microliter", "0.000001", "1", "0", false},
    {"ml", volume, "milliliter", "0.001", "1", "0", false},
    {"cm^3", volume, "cubic centimeter", "0.001", "1", "0", false},
    {"cl", volume, "centiliter", "0.01", "1", "0", false},
    {"dl", volume, "deciliter", "0.1", "1", "0", false},
    {"l", volume, "liter", "1", "1", "0", false},
    {"m^3", volume, "cubic meter", "1000", "1", "0", false},
    {"tsp", volume, "teaspoon", "0.00492892159375", "1", "0", false},
    {"tbsp", volume, "tablespoon", "0.01478676478125", "1", "0", false},
    {"fl oz", volume, "US fluid ounce", "0.0295735295625", "1", "0", false},
    {"cup", volume, "US cup", "0.2365882365", "1", "0", false},
    {"gal", volume, "US gallon", "3.785411784", "1", "0", false},
    {"imp gal", volume, "imperial gallon", "4.54609", "1", "0", false},

    {"mm^2", area, "square millimeter", "0.000001", "1", "0", false},
    {"cm^2", area, "square centimeter", "0.0001", "1", "0", false},
    {"m^2", area, "square meter", "1", "1", "0", false},
    {"ha", area, "hectare", "10000", "1", "0", false},
    {"km^2", area, "square kilometer", "1000000", "1", "0", false},
    {"ft^2", area, "square foot", "0.09290304", "1", "0", false},
    {"acre", area, "acre", "4046.8564224", "1", "0", false},
    {"mi^2", area, "square mile", "2589988.110336", "1", "0", false},

    {"km/h", speed, "kilometer per hour", "5", "18", "0", false},
    {"m/s", speed, "meter per second", "1", "1", "0", false},
    {"mph", speed, "mile per hour", "0.44704", "1", "0", false},
    {"kn", speed, "knot", "463", "900", "0", false},

    {"bit", data_size, "bit", "1", "8", "0", false},
    {"kbit", data_size, "kilobit", "125", "1", "0", false},
    {"Mbit", data_size, "megabit", "125e3", "1", "0", false},
    {"Gbit", data_size, "gigabit", "125e6", "1", "0", false},
    {"Tbit", data_size, "terabit", "125e9", "1", "0", false},
    {"B", data_size, "byte", "1", "1", "0", false},
    {"kB", data_size, "kilobyte", "1e3", "1", "0", false},
    {"MB", data_size, "megabyte", "1e6", "1", "0", false},
    {"GB", data_size, "gigabyte", "1e9", "1", "0", false},
    {"TB", data_size, "terabyte", "1e12", "1", "0", false},
    {"PB", data_size, "petabyte", "1e15", "1", "0", false},
    {"EB", data_size, "exabyte", "1e18", "1", "0", false},
    {"KiB", data_size, "kibibyte", "1024", "1", "0", false},
    {"MiB", data_size, "mebibyte", "1048576", "1", "0", false},
    {"GiB", data_size, "gibibyte", "1073741824", "1", "0", false},
    {"TiB", data_size, "tebibyte", "1099511627776", "1", "0", false},
    {"PiB", data_size, "pebibyte", "1125899906842624", "1", "0", false},
    {"EiB", data_size, "exbibyte", "1152921504606846976", "1", "0", false},

    {"ns", duration, "nanosecond", "1e-9", "1", "0", false},
    {"us", duration, "microsecond", "0.000001", "1", "0", false},
    {"ms", duration, "millisecond", "0.001", "1", "0", false},
    {"s", duration, "second", "1", "1", "0", false},
    {"min", duration, "minute", "60", "1", "0", false},
    {"h", duration, "hour", "3600", "1", "0", false},
    {"d", duration, "day", "86400", "1", "0", false},
    {"wk", duration, "week", "604800", "1", "0", false},
    {"yr", duration, "Julian year", "31557600", "1", "0", false}, // 365.25 days

    {"eV", energy, "electronvolt", "1.602176634e-19", "1", "0", false},
    {"J", energy, "joule", "1", "1", "0", false},
    {"kJ", energy, "kilojoule", "1000", "1", "0", false},
    {"MJ", energy, "megajoule", "1e6", "1", "0", false},
    {"GJ", energy, "gigajoule", "1e9", "1", "0", false},
    {"cal", energy, "calorie", "4.184", "1", "0", false},
    {"kcal", energy, "kilocalorie", "4184", "1", "0", false},
    {"BTU", energy, "British thermal unit", "1055.05585262", "1", "0", false},
    {"Wh", energy, "watt-hour", "3600", "1", "0", false},
    {"kWh", energy, "kilowatt-hour", "3600000", "1", "0", false},
    {"MWh", energy, "megawatt-hour", "36e8", "1", "0", false},
    {"GWh", energy, "gigawatt-hour", "36e11", "1", "0", false},

    {"mW", power, "milliwatt", "0.001", "1", "0", false},
    {"W", power, "watt", "1", "1", "0", false},
    {"kW", power, "kilowatt", "1000", "1", "0", false},
    {"MW", power, "megawatt", "1e6", "1", "0", false},
    {"GW", power, "gigawatt", "1e9", "1", "0", false},
    {"hp", power, "horsepower", "745.69987158227022", "1", "0", false},

    {"Pa", pressure, "pascal", "1", "1", "0", false},
    {"hPa", pressure, "hectopascal", "100", "1", "0", false},
    {"kPa", pressure, "kilopascal", "1000", "1", "0", false},
    {"MPa", pressure, "megapascal", "1e6", "1", "0", false},
    {"mbar", pressure, "millibar", "100", "1", "0", false},
    {"bar", pressure, "bar", "100000", "1", "0", false},
    {"mmHg", pressure, "millimeter of mercury", "133.322387415", "1", "0", false},
    {"psi", pressure, "pound per square inch", "4.4482216152605", "0.00064516", "0", false},
    {"atm", pressure, "standard atmosphere", "101325", "1", "0", false},

    {"grad", angle, "gradian", "0.9", "1", "0", false},
    {"deg", angle, "degree", "1", "1", "0", false},
    {"rad", angle, "radian", "180", "1", "0", true},
    {"turn", angle, "turn", "360", "1", "0", false},
};

struct unit_alias final {
    std::string_view alias;
    std::string_view symbol;
};

constexpr unit_alias ALIASES[] = {
    {"degC", "C"},
    {"degF", "F"},
    // octal escapes for U+00B0 DEGREE SIGN
    {"\302\260C", "C"},
    {"\302\260F", "F"},
    {"L", "l"},
    {"mL", "ml"},
};

constexpr calc_base BASES[] = {
    {"hex", 16, "hexadecimal"},
    {"oct", 8, "octal"},
    {"bin", 2, "binary"},
    {"dec", 10, "decimal"},
};

// the table holds valid literals only, which leaves no error to report
void set_literal(calc_value *out, std::string_view literal) {
    calc_error ignored = calc_error::none;
    calc_set_decimal(out, literal, &ignored);
}

calc_error factor_of(const calc_unit &unit, calc_value *out) {
    calc_value den;
    set_literal(out, unit.factor_num);
    set_literal(&den, unit.factor_den);
    calc_error error = calc_div(out, *out, den);
    if (error == calc_error::none && unit.per_pi) {
        calc_value pi;
        calc_set_pi(&pi);
        error = calc_div(out, *out, pi);
    }
    return error;
}

} // namespace

std::span<const calc_unit> calc_units() {
    return UNITS;
}

const calc_unit *calc_find_unit(std::string_view symbol) {
    for (const unit_alias &entry : ALIASES) {
        if (entry.alias == symbol) {
            symbol = entry.symbol;
            break;
        }
    }
    for (const calc_unit &unit : UNITS) {
        if (unit.symbol == symbol) {
            return &unit;
        }
    }
    return nullptr;
}

const calc_base *calc_find_base(std::string_view symbol) {
    for (const calc_base &base : BASES) {
        if (base.symbol == symbol) {
            return &base;
        }
    }
    return nullptr;
}

calc_error calc_convert(const calc_value &v, const calc_unit &from, const calc_unit &to, calc_value *out) {
    calc_value offset;
    calc_value factor;
    set_literal(&offset, from.offset);
    calc_error error = calc_add(out, v, offset);
    if (error == calc_error::none) {
        error = factor_of(from, &factor);
    }
    if (error == calc_error::none) {
        error = calc_mul(out, *out, factor);
    }
    if (error == calc_error::none) {
        error = factor_of(to, &factor);
    }
    if (error == calc_error::none) {
        error = calc_div(out, *out, factor);
    }
    if (error == calc_error::none) {
        set_literal(&offset, to.offset);
        error = calc_sub(out, *out, offset);
    }
    return error;
}
