#include "core/results.h"
#include "test_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace {

result_item uuid_item(std::string_view query) {
    test_recorder rec;
    rec.plugin = "uuid";
    test_run_plugin_query(&rec, query);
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

} // namespace

TEST_CASE("uuid: one UUIDv7 with a copy action", "[plugins][uuid]") {
    const u64 before = unix_ms_now();
    const result_item item = uuid_item("uuidgen");
    const u64 after = unix_ms_now();

    const std::string &uuid = item.title;
    REQUIRE(uuid.size() == 36);
    for (std::size_t i = 0; i < uuid.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        CHECK((dash ? uuid[i] == '-' : lower_hex(uuid[i])));
    }
    CHECK(uuid[14] == '7');
    CHECK(std::string_view{"89ab"}.find(uuid[19]) != std::string_view::npos);

    const std::string millis = uuid.substr(0, 8) + uuid.substr(9, 4);
    const u64 stamp = std::strtoull(millis.c_str(), nullptr, 16);
    CHECK(stamp >= before);
    CHECK(stamp <= after);

    CHECK(item.subtitle.empty());
    REQUIRE(item.actions.size() == 1);
    CHECK(item.actions[0].kind == action_kind::copy);
    CHECK(item.actions[0].label == "Copy");
    CHECK(item.actions[0].args == std::vector<std::string>{uuid});
}

TEST_CASE("uuid: every query draws a new value and Tab changes the query", "[plugins][uuid]") {
    const result_item first = uuid_item("uuidgen");
    const result_item second = uuid_item("uuidgen ");
    CHECK(first.title != second.title);
    CHECK(first.completion == "uuidgen ");
    CHECK(second.completion == "uuidgen");
}
