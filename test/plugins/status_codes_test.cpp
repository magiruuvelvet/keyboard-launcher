#include "core/results.h"
#include "core/types.h"
#include "test_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::vector<std::string> titles_for(std::string_view protocol, std::string_view filter) {
    test_recorder rec;
    rec.plugin = "status-codes";
    rec.settings.emplace_back("protocol", protocol);
    test_run_plugin_query(&rec, filter);
    CHECK(rec.diagnostics.empty());
    std::vector<std::string> out;
    for (const result_item &item : rec.items) {
        out.push_back(item.title);
    }
    return out;
}

void check_ascending(const std::vector<std::string> &titles, std::string_view first, std::string_view last) {
    REQUIRE(titles.size() > 2);
    CHECK(titles.front() == first);
    CHECK(titles.back() == last);
    for (std::size_t i = 1; i < titles.size(); ++i) {
        CHECK(titles[i - 1] < titles[i]);
    }
}

} // namespace

TEST_CASE("status-codes: a missing or unknown protocol fails create", "[plugins][status-codes]") {
    test_recorder missing;
    missing.plugin = "status-codes";
    CHECK(test_plugin_create_fails(&missing));

    test_recorder unknown;
    unknown.plugin = "status-codes";
    unknown.settings.emplace_back("protocol", "HTTP");
    CHECK(test_plugin_create_fails(&unknown));
}

TEST_CASE(
    "status-codes: an empty filter lists every code of the protocol in ascending order", "[plugins][status-codes]") {
    check_ascending(titles_for("http", " "), "100", "511");
    check_ascending(titles_for("smtp", " "), "211", "556");
}

TEST_CASE("status-codes: digits filter by code prefix", "[plugins][status-codes]") {
    CHECK(
        titles_for("http", "40") ==
        std::vector<std::string>{"400", "401", "402", "403", "404", "405", "406", "407", "408", "409"});
    CHECK(titles_for("http", " 404 ") == std::vector<std::string>{"404"});
    CHECK(titles_for("http", "4040").empty());
    CHECK(titles_for("smtp", "55") == std::vector<std::string>{"550", "551", "552", "553", "554", "555", "556"});
    CHECK(titles_for("smtp", "404").empty());
}

TEST_CASE("status-codes: other text filters by name", "[plugins][status-codes]") {
    CHECK(titles_for("http", "too LARGE") == std::vector<std::string>{"413", "431"});
    CHECK(titles_for("http", "teapot").empty());
    CHECK(titles_for("smtp", "does not accept") == std::vector<std::string>{"521", "556"});
}

TEST_CASE("status-codes: an item shows code and name and copies both", "[plugins][status-codes]") {
    test_recorder rec;
    rec.plugin = "status-codes";
    rec.settings.emplace_back("protocol", "http");
    test_run_plugin_query(&rec, "404");
    REQUIRE(rec.items.size() == 1);
    const result_item &item = rec.items[0];
    CHECK(item.title == "404");
    CHECK(item.subtitle == "Not Found");
    REQUIRE(item.actions.size() == 1);
    CHECK(item.actions[0].kind == action_kind::copy);
    CHECK(item.actions[0].label == "Copy");
    CHECK(item.actions[0].args == std::vector<std::string>{"404 Not Found"});
}
