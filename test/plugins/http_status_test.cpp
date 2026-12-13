#include "core/results.h"
#include "core/types.h"
#include "test_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::vector<std::string> titles_for(std::string_view filter) {
    test_recorder rec;
    rec.plugin = "http-status";
    test_run_plugin_query(&rec, filter);
    CHECK(rec.diagnostics.empty());
    std::vector<std::string> out;
    for (const result_item &item : rec.items) {
        out.push_back(item.title);
    }
    return out;
}

} // namespace

TEST_CASE("http-status: an empty filter lists every code in ascending order", "[plugins][http-status]") {
    const std::vector<std::string> titles = titles_for(" ");
    REQUIRE(titles.size() > 2);
    CHECK(titles.front() == "100");
    CHECK(titles.back() == "511");
    for (std::size_t i = 1; i < titles.size(); ++i) {
        CHECK(titles[i - 1] < titles[i]);
    }
}

TEST_CASE("http-status: digits filter by code prefix", "[plugins][http-status]") {
    CHECK(
        titles_for("40") ==
        std::vector<std::string>{"400", "401", "402", "403", "404", "405", "406", "407", "408", "409"});
    CHECK(titles_for(" 404 ") == std::vector<std::string>{"404"});
    CHECK(titles_for("4040").empty());
}

TEST_CASE("http-status: other text filters by name", "[plugins][http-status]") {
    CHECK(titles_for("too LARGE") == std::vector<std::string>{"413", "431"});
    CHECK(titles_for("teapot").empty());
}

TEST_CASE("http-status: an item shows code and name and copies both", "[plugins][http-status]") {
    test_recorder rec;
    rec.plugin = "http-status";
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
