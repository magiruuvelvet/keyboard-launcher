#include "plugins/kiten/kiten_format.h"
#include "test_plugin.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <sys/stat.h>

namespace {

// makes dir the only generic data location for the override's lifetime, which keeps an installed
// Kiten dictionary out of the tests
struct data_dirs_override final {
    std::optional<std::string> home;
    std::optional<std::string> dirs;

    explicit data_dirs_override(const std::string &dir) {
        this->home = saved("XDG_DATA_HOME");
        this->dirs = saved("XDG_DATA_DIRS");
        REQUIRE(::setenv("XDG_DATA_HOME", dir.c_str(), 1) == 0);
        REQUIRE(::setenv("XDG_DATA_DIRS", dir.c_str(), 1) == 0);
    }

    ~data_dirs_override() {
        restore("XDG_DATA_HOME", this->home);
        restore("XDG_DATA_DIRS", this->dirs);
    }

    static std::optional<std::string> saved(const char *name) {
        const char *value = std::getenv(name);
        return value != nullptr ? std::optional<std::string>{value} : std::nullopt;
    }

    static void restore(const char *name, const std::optional<std::string> &value) {
        if (value.has_value()) {
            ::setenv(name, value->c_str(), 1);
        } else {
            ::unsetenv(name);
        }
    }

    data_dirs_override(const data_dirs_override &) = delete;
    data_dirs_override &operator=(const data_dirs_override &) = delete;
};

// EDICT is EUC-JP: 感じ, 漢字表 and 漢字, the uncommon 漢字表 ahead of the common 漢字 in the file
constexpr std::string_view EDICT_FIXTURE =
    "\xB4\xB6\xA4\xB8 [\xA4\xAB\xA4\xF3\xA4\xB8] /(n) feeling/(P)/\n"
    "\xB4\xC1\xBB\xFA\xC9\xBD [\xA4\xAB\xA4\xF3\xA4\xB8\xA4\xD2\xA4\xE7\xA4\xA6] /(n) kanji table/\n"
    "\xB4\xC1\xBB\xFA [\xA4\xAB\xA4\xF3\xA4\xB8] /(n) Chinese characters/kanji/(P)/\n";

std::vector<std::string> titles_of(const test_recorder &rec) {
    std::vector<std::string> titles;
    for (const result_item &item : rec.items) {
        titles.push_back(item.title);
    }
    return titles;
}

} // namespace

TEST_CASE("kiten: the title shows readings only where they differ from the word", "[plugins][kiten]") {
    CHECK(kiten_title({"", "漢字", {"かんじ"}, {}}) == "漢字 【かんじ】");
    CHECK(kiten_title({"", "漢字", {"かんじ", "", "かじ"}, {}}) == "漢字 【かんじ、かじ】");
    CHECK(kiten_title({"", "かな", {}, {}}) == "かな");
    CHECK(kiten_title({"", "かな", {"かな"}, {}}) == "かな");
    CHECK(kiten_readings_text({"", "かな", {"かな"}, {}}).empty());
}

TEST_CASE("kiten: a missing dictionary reports a diagnostic and yields no items", "[plugins][kiten]") {
    const test_scratch_dir scratch;
    const data_dirs_override data_dirs{scratch.path};

    test_recorder rec;
    rec.plugin = "kiten";
    test_run_plugin_query(&rec, "漢字");

    CHECK(rec.items.empty());
    CHECK(rec.diagnostics.size() == 1);
}

TEST_CASE("kiten: lookups keep libkiten's order and stop at the item cap", "[plugins][kiten]") {
    const test_scratch_dir scratch;
    const std::string kiten_dir = paths_join(scratch.path, "kiten");
    REQUIRE(::mkdir(kiten_dir.c_str(), 0700) == 0);
    test_write_file(paths_join(kiten_dir, "edict"), EDICT_FIXTURE);
    // a comment alone gives libkiten no conjugations, which no query here needs
    test_write_file(paths_join(kiten_dir, "vconj"), "#\n");
    const data_dirs_override data_dirs{scratch.path};

    test_recorder rec;
    rec.plugin = "kiten";
    test_run_plugin_query(&rec, " 漢字 ");

    REQUIRE(titles_of(rec) == std::vector<std::string>{"漢字 【かんじ】", "漢字表 【かんじひょう】"});
    CHECK(rec.diagnostics.empty());

    const result_item &item = rec.items[0];
    CHECK(item.subtitle == "(n) Chinese characters; kanji");
    REQUIRE(item.actions.size() == 4);
    CHECK(item.actions[0].args == std::vector<std::string>{"漢字 【かんじ】\n(n) Chinese characters; kanji"});
    CHECK(item.actions[1].args == std::vector<std::string>{"漢字"});
    CHECK(item.actions[2].args == std::vector<std::string>{"かんじ"});
    CHECK(item.actions[3].args == std::vector<std::string>{"(n) Chinese characters; kanji"});

    test_recorder capped;
    capped.plugin = "kiten";
    capped.item_cap = 1;
    test_run_plugin_query(&capped, "漢字");
    CHECK(titles_of(capped) == std::vector<std::string>{"漢字 【かんじ】"});
}
