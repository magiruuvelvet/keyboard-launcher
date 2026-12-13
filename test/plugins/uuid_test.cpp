#include "core/results.h"
#include "test_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

test_recorder run(std::string_view query, std::optional<std::string_view> argument) {
    test_recorder rec;
    rec.plugin = "uuid";
    test_run_plugin_match(&rec, query, argument);
    return rec;
}

result_item uuid_item(std::string_view query, std::string_view argument) {
    const test_recorder rec = run(query, argument);
    REQUIRE(rec.items.size() == 1);
    return rec.items[0];
}

u64 unix_ms_now() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

bool lower_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

// the 8-4-4-4-12 form with the version digit and an RFC 9562 variant, plus the single copy action
void check_uuid(const result_item &item, char version) {
    const std::string &uuid = item.title;
    REQUIRE(uuid.size() == 36);
    for (std::size_t i = 0; i < uuid.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        CHECK((dash ? uuid[i] == '-' : lower_hex(uuid[i])));
    }
    CHECK(uuid[14] == version);
    CHECK(std::string_view{"89ab"}.find(uuid[19]) != std::string_view::npos);

    CHECK(item.subtitle.empty());
    REQUIRE(item.actions.size() == 1);
    CHECK(item.actions[0].kind == action_kind::copy);
    CHECK(item.actions[0].label == "Copy");
    CHECK(item.actions[0].args == std::vector<std::string>{uuid});
}

} // namespace

TEST_CASE("uuid: version 7 leads with the Unix milliseconds", "[plugins][uuid]") {
    const u64 before = unix_ms_now();
    const result_item item = uuid_item("uuidgen 7", "7");
    const u64 after = unix_ms_now();
    check_uuid(item, '7');

    const std::string millis = item.title.substr(0, 8) + item.title.substr(9, 4);
    const u64 stamp = std::strtoull(millis.c_str(), nullptr, 16);
    CHECK(stamp >= before);
    CHECK(stamp <= after);
}

TEST_CASE("uuid: version 4", "[plugins][uuid]") {
    check_uuid(uuid_item("uuidgen 4", " 4 "), '4');
}

TEST_CASE("uuid: every query draws a new value and completes to itself", "[plugins][uuid]") {
    const result_item first = uuid_item("uuidgen 4", "4");
    const result_item second = uuid_item("uuidgen 4", "4");
    CHECK(first.title != second.title);
    CHECK(first.completion == "uuidgen 4");
}

TEST_CASE("uuid: without an argument the versions are suggested", "[plugins][uuid]") {
    const auto check_suggestions = [](std::string_view query, std::optional<std::string_view> argument) {
        const test_recorder rec = run(query, argument);
        REQUIRE(rec.items.size() == 2);
        CHECK(rec.items[0].title == "UUIDv7");
        CHECK(rec.items[0].completion == "uuidgen 7");
        CHECK(rec.items[1].title == "UUIDv4");
        CHECK(rec.items[1].completion == "uuidgen 4");
        CHECK(rec.items[0].actions.empty());
        CHECK(rec.items[1].actions.empty());
    };
    check_suggestions("uuidgen", std::nullopt);
    check_suggestions("uuidgen  ", " ");
}

TEST_CASE("uuid: another argument yields nothing", "[plugins][uuid]") {
    CHECK(run("uuidgen 5", "5").items.empty());
    CHECK(run("uuidgen 47", "47").items.empty());
}
