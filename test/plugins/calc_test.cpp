#include "core/results.h"
#include "test_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace {

test_recorder run(std::string_view query) {
    test_recorder rec;
    rec.plugin = "calc";
    test_run_plugin_query(&rec, query);
    return rec;
}

// the single item of a query that must yield one
result_item item_for(std::string_view query) {
    const test_recorder rec = run(query);
    CHECK(rec.diagnostics.empty());
    REQUIRE(rec.items.size() == 1);
    return rec.items[0];
}

std::string title_of(std::string_view query) {
    return item_for(query).title;
}

// the single diagnostic of a query that must yield no item
std::string diagnostic_for(std::string_view query) {
    const test_recorder rec = run(query);
    CHECK(rec.items.empty());
    REQUIRE(rec.diagnostics.size() == 1);
    return rec.diagnostics[0];
}

bool yields_nothing(std::string_view query) {
    const test_recorder rec = run(query);
    return rec.items.empty() && rec.diagnostics.empty();
}

std::vector<std::string> keys_of(const test_recorder &rec) {
    std::vector<std::string> out;
    for (const result_item &item : rec.items) {
        out.push_back(item.key);
    }
    return out;
}

std::vector<std::string> actions_of(const result_item &item) {
    std::vector<std::string> out;
    for (const result_action &action : item.actions) {
        CHECK(action.kind == action_kind::copy);
        out.push_back(action.label + "=" + action.args.at(0));
    }
    return out;
}

} // namespace

TEST_CASE("calc: decimal literals are exact", "[plugins][calc]") {
    const result_item item = item_for("0.1+0.2");
    CHECK(item.title == "0.3");
    CHECK(item.subtitle == "0.1+0.2");
    CHECK(item.completion == "0.3");
    CHECK(actions_of(item) == std::vector<std::string>{"Copy=0.3"});
    CHECK(title_of(".5 * 1e-3") == "0.0005");
    CHECK(title_of("0x1F + 0o7 + 0b11") == "41");
}

TEST_CASE("calc: precedence", "[plugins][calc]") {
    CHECK(title_of("-2^2") == "-4");
    CHECK(title_of("2^3^2") == "512");
    CHECK(title_of("2^-1") == "0.5");
    CHECK(title_of("1 + 2 * (3 - 1) / 4") == "2");
}

TEST_CASE("calc: incomplete input yields nothing", "[plugins][calc]") {
    CHECK(yields_nothing("3+"));
    CHECK(yields_nothing("sqrt("));
    CHECK(yields_nothing("(1"));
    CHECK(yields_nothing("2."));
    CHECK(yields_nothing("0x"));
    CHECK(yields_nothing("2 pi"));
    // the complete part's error stays unreported while the query is incomplete
    CHECK(yields_nothing("1/0 +"));
}

TEST_CASE("calc: a number that reads back unchanged yields nothing", "[plugins][calc]") {
    CHECK(yields_nothing("42"));
    CHECK(yields_nothing(" -2.5 "));
    CHECK(title_of("1e3") == "1000");
    CHECK(title_of("0xff") == "255");
    CHECK(title_of("(42)") == "42");
    CHECK(item_for("2/3").subtitle.starts_with("\xE2\x89\x88 0.666"));
}

TEST_CASE("calc: expressions without a finite real result report a diagnostic", "[plugins][calc]") {
    CHECK(diagnostic_for("1/0") == "Division by zero");
    CHECK(diagnostic_for("1/(pi-pi)") == "Division by zero");
    CHECK(diagnostic_for("0^-1") == "Zero raised to a negative power");
    CHECK(diagnostic_for("(-8)^(1/3)") == "A negative number raised to a non-integer power has no real result");
    CHECK(diagnostic_for("sqrt(-1)") == "sqrt has no real result for this argument");
    CHECK(diagnostic_for("ln(0)") == "ln has no real result for this argument");
    CHECK(diagnostic_for("log(-2)") == "log has no real result for this argument");
    CHECK(diagnostic_for("asin(2)") == "asin has no real result for this argument");
    CHECK(diagnostic_for("acos(-1.5)") == "acos has no real result for this argument");
    CHECK(diagnostic_for("exp(1e100)") == "The result is too large");
}

TEST_CASE("calc: rational roots stay exact", "[plugins][calc]") {
    const result_item exact = item_for("sqrt(9/4)");
    CHECK(exact.title == "1.5");
    CHECK(exact.subtitle == "sqrt(9/4)");
    CHECK(title_of("cbrt(-27)") == "-3");

    const result_item approximate = item_for("sqrt(2)");
    CHECK(approximate.title.starts_with("1.41421356237309504880168872420969807856967187537"));
    CHECK(approximate.title.size() == 51);
    CHECK(approximate.subtitle == "sqrt(2)");
}

TEST_CASE("calc: a non-terminating rational shows as a fraction", "[plugins][calc]") {
    const result_item item = item_for("1/3*2");
    CHECK(item.title == "2/3");
    const std::string approximation = "0." + std::string(49, '6') + "7";
    CHECK(item.subtitle == "\xE2\x89\x88 " + approximation);
    CHECK(item.completion == "(2/3)");
    CHECK(actions_of(item) == std::vector<std::string>{"Copy=2/3", "Copy approximation=" + approximation});

    CHECK(item_for("-1/7").completion == "(-1/7)");
    CHECK(item_for("-5/2").completion == "(-2.5)");
    // the parenthesized completion chains without binding the operator to a part of it
    CHECK(title_of("(2/3)^2") == "4/9");
}

TEST_CASE("calc: round takes halves away from zero", "[plugins][calc]") {
    CHECK(title_of("round(2.5)") == "3");
    CHECK(title_of("round(-2.5)") == "-3");
    CHECK(title_of("round(2.49)") == "2");
    CHECK(title_of("round(-pi)") == "-3");
    CHECK(title_of("floor(-1/2)") == "-1");
    CHECK(title_of("ceil(-1/2)") == "0");
}

TEST_CASE("calc: approximations are positional from 1e-10 up to below 1e50", "[plugins][calc]") {
    constexpr std::string_view PI = "31415926535897932384626433832795028841971693993751";
    const std::string mantissa = "3." + std::string{PI.substr(1)};
    CHECK(title_of("pi*10^49") == PI);
    CHECK(title_of("pi*10^50") == mantissa + "e50");
    CHECK(title_of("pi/10^10") == "0.000000000" + std::string{PI});
    CHECK(title_of("pi/10^11") == mantissa + "e-11");
    CHECK(title_of("sin(0)") == "0");
}

TEST_CASE("calc: exact values beyond the limits continue approximately", "[plugins][calc]") {
    const result_item power = item_for("3^1000000");
    CHECK(power.title.ends_with("e477121"));
    CHECK(power.subtitle == "3^1000000");
    // 12 042 digits exceed the length of an exact title
    CHECK(title_of("2^40000").ends_with("e12041"));
    CHECK(title_of("1e999999+1") == "1e999999");
}

TEST_CASE("calc: a unit lists every other unit of its kind", "[plugins][calc]") {
    const test_recorder rec = run("5 km");
    CHECK(rec.diagnostics.empty());
    CHECK(keys_of(rec) == std::vector<std::string>{"m", "mm", "cm", "in", "ft", "yd", "mi", "nmi"});
    REQUIRE_FALSE(rec.items.empty());
    CHECK(rec.items[0].title == "5000 m");
    CHECK(rec.items[0].subtitle == "meter");
    CHECK(rec.items[0].completion == "5000 m");
}

TEST_CASE("calc: a target converts to one unit", "[plugins][calc]") {
    const result_item item = item_for("5 km to mi");
    CHECK(item.key == "mi");
    CHECK(item.title.starts_with("3.10685596118666"));
    CHECK(item.title.ends_with(" mi"));
    CHECK(item.subtitle == "\xE2\x89\x88 mile");
    CHECK(item.completion == "(78125/25146) mi");
    const std::string value = item.title.substr(0, item.title.size() - 3);
    CHECK(actions_of(item) == std::vector<std::string>{"Copy=" + value, "Copy with unit=" + item.title});

    CHECK(title_of("5eV to J") == "0.000000000000000000801088317 J");
    CHECK(title_of("1 gal to fl oz") == "128 fl oz");
    CHECK(title_of("1 imp gal to L") == "4.54609 l");
    CHECK(title_of("2   fl   oz   to tbsp") == "4 tbsp");
    CHECK(title_of("1 GiB to MiB") == "1024 MiB");
}

TEST_CASE("calc: temperatures are absolute", "[plugins][calc]") {
    CHECK(title_of("-40 C to F") == "-40 F");
    CHECK(title_of("10 degC to degF") == "50 F");
    CHECK(title_of("20\302\260C to \302\260F") == "68 F");
    CHECK(title_of("-40 \302\260F to C") == "-40 C");
    CHECK(title_of("0 K to C") == "-273.15 C");
    CHECK(item_for("0 K to C").completion == "(-273.15) C");
}

TEST_CASE("calc: radians go through pi", "[plugins][calc]") {
    const result_item item = item_for("180 deg to rad");
    CHECK(item.title.starts_with("3.14159265358979323846"));
    CHECK(item.subtitle == "\xE2\x89\x88 radian");
}

TEST_CASE("calc: unknown or partial units yield nothing", "[plugins][calc]") {
    CHECK(yields_nothing("5 k"));
    CHECK(yields_nothing("5 km to"));
    CHECK(yields_nothing("5 km to m2"));
    CHECK(yields_nothing("5 KM"));
    CHECK(yields_nothing("1/0 km to xyz"));
}

TEST_CASE("calc: unit diagnostics", "[plugins][calc]") {
    CHECK(diagnostic_for("5 km to kg") == "km doesn't convert to kg");
    CHECK(diagnostic_for("5 km to hex") == "km doesn't convert to hex");
    CHECK(diagnostic_for("5 to km") == "Converting to km needs a unit after the number");
    CHECK(diagnostic_for("1/0 km") == "Division by zero");
}

TEST_CASE("calc: the help prefix lists functions, then constants", "[plugins][calc]") {
    test_recorder rec;
    rec.plugin = "calc";
    rec.settings.emplace_back("help_prefix", "?calc");
    test_run_plugin_query(&rec, "?calc");
    CHECK(rec.diagnostics.empty());
    CHECK(
        keys_of(rec) == std::vector<std::string>{"sqrt", "cbrt", "abs", "exp", "ln", "log", "sin", "cos", "tan", "asin",
                            "acos", "atan", "floor", "ceil", "round", "pi", "e"});
    REQUIRE(rec.items.size() == 17);
    CHECK(rec.items[0].title == "sqrt(x)");
    CHECK(rec.items[0].subtitle == "Square root");
    CHECK(rec.items[0].completion == "sqrt(");
    CHECK(rec.items[0].actions.empty());
    CHECK(rec.items[15].title == "pi");
    CHECK(rec.items[15].completion == "pi");

    // the filter covers the descriptions too
    test_recorder filtered;
    filtered.plugin = "calc";
    filtered.settings.emplace_back("help_prefix", "?calc");
    test_run_plugin_query(&filtered, "?calc  logarithm");
    CHECK(keys_of(filtered) == std::vector<std::string>{"ln", "log", "e"});
}

TEST_CASE("calc: an empty help prefix fails create", "[plugins][calc]") {
    test_recorder rec;
    rec.plugin = "calc";
    rec.settings.emplace_back("help_prefix", "");
    CHECK(test_plugin_create_fails(&rec));
}

TEST_CASE("calc: integer bases", "[plugins][calc]") {
    const result_item hex = item_for("255 to hex");
    CHECK(hex.title == "0xff");
    CHECK(hex.subtitle == "hexadecimal");
    CHECK(hex.completion == "0xff");

    const result_item negative = item_for("-5 to bin");
    CHECK(negative.title == "-0b101");
    CHECK(negative.completion == "(-0b101)");
    CHECK(title_of("0o17 to dec") == "15");

    CHECK(diagnostic_for("1.5 to hex") == "Only an exact integer converts to hex");
    CHECK(diagnostic_for("pi to oct") == "Only an exact integer converts to oct");
}
