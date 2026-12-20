#pragma once

#include "plugins/calc/calc_value.h"

#include <span>
#include <string_view>

struct calc_parse_result final {
    bool complete = false;               // false for anything but a complete expression
    calc_error error = calc_error::none; // the first evaluation error, value unspecified then
    std::string_view function;           // the function of a domain error, empty for an operator
    std::string_view unit_part;          // the query from the first letter or ° after the expression, or empty
};

// a function or constant the parser knows
struct calc_name final {
    std::string_view name;
    std::string_view description;      // a source text for the translate service
    calc_function fn;                  // functions only
    void (*constant)(calc_value *out); // null for a function
};

// functions in the order of the specification, then the constants
std::span<const calc_name> calc_names();

// evaluates text into out. a letter where an operator could follow ends the expression
void calc_parse(std::string_view text, calc_value *out, calc_parse_result *result);
