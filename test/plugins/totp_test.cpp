#include "core/results.h"
#include "plugins/totp/totp_db.h"
#include "plugins/totp/totp_otp.h"
#include "test_plugin.h"
#include "test_scratch.h"
#include "test_totp.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <unistd.h>

namespace {

constexpr std::string_view PASSPHRASE = "correct horse";

using settings_list = std::vector<std::pair<std::string, std::string>>;

bool refused(settings_list settings) {
    test_recorder rec;
    rec.plugin = "totp";
    rec.settings = std::move(settings);
    return test_plugin_create_fails(&rec);
}

// a scratch directory with a database path inside, and a recorder pointing at it
struct fixture final {
    test_scratch_dir dir;
    std::string database;
    totp_header header;
    test_recorder rec;

    explicit fixture(settings_list extra = {})
        : database(paths_join(dir.path, "totp.kltotp")),
          header(test_totp_header()) {
        this->rec.plugin = "totp";
        this->rec.settings = {{"database", this->database}};
        for (auto &setting : extra) {
            this->rec.settings.push_back(std::move(setting));
        }
    }

    void write(std::span<const totp_entry> entries) {
        test_totp_write(this->database, PASSPHRASE, this->header, entries);
    }
};

void query(test_plugin_session *session, std::optional<std::string_view> filter = std::nullopt) {
    session->rec->items.clear();
    session->rec->diagnostics.clear();
    test_session_match(session, "otp", filter);
}

u32 submit(test_plugin_session *session, std::string_view passphrase) {
    session->rec->diagnostics.clear();
    return session->plugin->submit(session->state, str_from("unlock"), str_from("unlock"), str_from(passphrase));
}

u32 invoke(test_plugin_session *session, std::string_view action, std::string_view key) {
    session->rec->diagnostics.clear();
    session->rec->follow_ups.clear();
    return session->plugin->invoke(session->state, str_from(action), str_from(key));
}

bool shows_unlock(const test_recorder &rec) {
    return rec.items.size() == 1 && rec.items[0].title == "Unlock";
}

std::vector<std::string> titles(const test_recorder &rec) {
    std::vector<std::string> out;
    for (const result_item &item : rec.items) {
        out.push_back(item.title);
    }
    return out;
}

s64 unix_now() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

std::string code_at(const totp_entry &entry, s64 unix_time, u64 offset) {
    char code[TOTP_MAX_CODE_LEN];
    const u64 counter = totp_counter(unix_time, entry.params.period) + offset;
    return std::string{code, totp_code(entry.params, entry.secret, counter, code)};
}

} // namespace

TEST_CASE("totp: create refuses invalid settings", "[plugins][totp]") {
    CHECK(refused({{"database", ""}}));
    CHECK(refused({{"lock_after_seconds", "0"}}));
    CHECK(refused({{"lock_after_seconds", "five"}}));
    CHECK(refused({{"icon", ""}}));
    CHECK(refused({{"hide_obsolete", "yes"}}));

    CHECK_FALSE(refused({}));
    CHECK_FALSE(refused({{"database", "totp.kltotp"}, {"lock_after_seconds", "60"}, {"icon", "lock"}}));
}

TEST_CASE("totp: a missing database states the path and the command that creates it", "[plugins][totp]") {
    fixture f;
    test_plugin_session session{&f.rec};
    query(&session);
    CHECK(f.rec.items.empty());
    REQUIRE(f.rec.diagnostics.size() == 1);
    CHECK(f.rec.diagnostics[0].find(f.database) != std::string::npos);
    CHECK(f.rec.diagnostics[0].find("kbd-launcher-totp --database " + f.database + " init") != std::string::npos);
}

TEST_CASE("totp: the database defaults to the config directory", "[plugins][totp]") {
    test_recorder rec;
    rec.plugin = "totp";
    test_run_plugin_query(&rec, std::nullopt);
    REQUIRE(rec.diagnostics.size() == 1);
    CHECK(rec.diagnostics[0].starts_with("No database exists at /config/totp.kltotp."));
}

TEST_CASE("totp: a refused header is reported instead of the Unlock item", "[plugins][totp]") {
    fixture f;
    test_write_file(f.database, "not a database at all, but long enough to hold a header and a tag");
    test_plugin_session session{&f.rec};
    query(&session);
    CHECK(f.rec.items.empty());
    REQUIRE(f.rec.diagnostics.size() == 1);
    CHECK(f.rec.diagnostics[0] == f.database + " is not a TOTP database");
}

TEST_CASE("totp: while locked a single Unlock item prompts for the passphrase", "[plugins][totp]") {
    fixture f;
    const totp_entry entries[] = {test_totp_entry("github", "secret")};
    f.write(entries);
    test_plugin_session session{&f.rec};
    query(&session, "git");

    REQUIRE(shows_unlock(f.rec));
    const result_item &item = f.rec.items[0];
    CHECK(item.subtitle == f.database);
    CHECK(item.image == item_image{image_kind::icon, "dialog-password"});
    REQUIRE(item.actions.size() == 1);
    CHECK(item.actions[0].label == "Unlock");
    CHECK(item.actions[0].kind == action_kind::prompt);
    CHECK(item.actions[0].args == std::vector<std::string>{"unlock", "Passphrase"});
}

TEST_CASE("totp: a wrong passphrase keeps the results, the right one lists the entries", "[plugins][totp]") {
    fixture f{{{"icon", "lock"}}};
    totp_entry github = test_totp_entry("github", "secret-1");
    github.image_kind = TOTP_IMAGE_FILE;
    github.image = "icons/github.svg";
    totp_entry bank = test_totp_entry("bank", "secret-2", {TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA256, 8, 60});
    totp_entry steam = test_totp_entry("Steam", "secret-3", {TOTP_FORMAT_STEAM, TOTP_ALGORITHM_SHA1, 5, 30});
    steam.image_kind = TOTP_IMAGE_TEXT;
    steam.image = "S";
    totp_entry plain = test_totp_entry("plain", "secret-4");
    const totp_entry entries[] = {github, bank, steam, plain};
    f.write(entries);

    test_plugin_session session{&f.rec};
    query(&session);
    REQUIRE(shows_unlock(f.rec));

    CHECK(submit(&session, "wrong") == KBL_INVOKE_KEEP_RESULTS);
    CHECK(f.rec.diagnostics == std::vector<std::string>{"Wrong passphrase or damaged database"});

    CHECK(submit(&session, PASSPHRASE) == KBL_INVOKE_KEEP_SHOWN);
    CHECK(f.rec.diagnostics.empty());
    query(&session);
    REQUIRE(titles(f.rec) == std::vector<std::string>{"Steam", "bank", "github", "plain"});
    CHECK(f.rec.layout == section_layout::list);

    const result_item &steam_item = f.rec.items[0];
    CHECK(steam_item.key == "Steam");
    CHECK(steam_item.subtitle == "Steam");
    CHECK(steam_item.image == item_image{image_kind::text, "S"});
    CHECK(steam_item.completion.empty());

    CHECK(f.rec.items[1].subtitle == "SHA256 \xC2\xB7 8 digits \xC2\xB7 60 s");
    CHECK(f.rec.items[1].image == item_image{image_kind::icon, "lock"});
    CHECK(f.rec.items[2].image == item_image{image_kind::file, f.dir.path + "/icons/github.svg"});
    CHECK(f.rec.items[3].subtitle.empty());

    std::vector<std::string> labels;
    for (const result_action &action : f.rec.items[3].actions) {
        labels.push_back(action.label);
        CHECK(action.kind == action_kind::invoke);
    }
    CHECK(labels == std::vector<std::string>{"Copy code", "Copy next code", "Lock"});

    query(&session, "IT");
    CHECK(titles(f.rec) == std::vector<std::string>{"github"});
}

TEST_CASE("totp: obsolete entries are listed unless hide_obsolete is set", "[plugins][totp]") {
    for (const bool hide : {false, true}) {
        fixture f{{{"hide_obsolete", hide ? "true" : "false"}}};
        totp_entry old = test_totp_entry("old", "secret-1");
        old.flags = TOTP_FLAG_OBSOLETE;
        const totp_entry entries[] = {old, test_totp_entry("new", "secret-2")};
        f.write(entries);

        test_plugin_session session{&f.rec};
        REQUIRE(submit(&session, PASSPHRASE) == KBL_INVOKE_KEEP_SHOWN);
        query(&session);
        const std::vector<std::string> expected =
            hide ? std::vector<std::string>{"new"} : std::vector<std::string>{"new", "old"};
        CHECK(titles(f.rec) == expected);
    }
}

TEST_CASE("totp: copy actions hand over the current and the next code as sensitive copies", "[plugins][totp]") {
    fixture f;
    const totp_entry entry = test_totp_entry("github", "12345678901234567890");
    const totp_entry entries[] = {entry};
    f.write(entries);
    test_plugin_session session{&f.rec};
    REQUIRE(submit(&session, PASSPHRASE) == KBL_INVOKE_KEEP_SHOWN);

    const auto check_copy = [&session, &entry](std::string_view action, u64 offset) {
        const s64 before = unix_now();
        CHECK(invoke(&session, action, "github") == KBL_INVOKE_HIDE);
        const s64 after = unix_now();
        REQUIRE(session.rec->follow_ups.size() == 1);
        const result_action &copy = session.rec->follow_ups[0];
        CHECK(copy.kind == action_kind::copy);
        CHECK(copy.sensitive);
        REQUIRE(copy.args.size() == 1);
        // a period rollover between the two clock reads allows either code
        CHECK((copy.args[0] == code_at(entry, before, offset) || copy.args[0] == code_at(entry, after, offset)));
    };
    check_copy("copy", 0);
    check_copy("copy-next", 1);
}

TEST_CASE("totp: Lock wipes the key, and copies then report the lock", "[plugins][totp]") {
    fixture f;
    const totp_entry entries[] = {test_totp_entry("github", "secret")};
    f.write(entries);
    test_plugin_session session{&f.rec};
    REQUIRE(submit(&session, PASSPHRASE) == KBL_INVOKE_KEEP_SHOWN);

    CHECK(invoke(&session, "copy", "gone") == KBL_INVOKE_KEEP_RESULTS);
    CHECK(f.rec.diagnostics == std::vector<std::string>{"The entry no longer exists"});

    CHECK(invoke(&session, "lock", "github") == KBL_INVOKE_KEEP_SHOWN);
    query(&session);
    CHECK(shows_unlock(f.rec));

    CHECK(invoke(&session, "copy", "github") == KBL_INVOKE_KEEP_RESULTS);
    CHECK(f.rec.follow_ups.empty());
    CHECK(f.rec.diagnostics == std::vector<std::string>{"The database is locked"});
}

TEST_CASE("totp: a rewritten file is read again, a new passphrase locks", "[plugins][totp]") {
    fixture f;
    const totp_entry first[] = {test_totp_entry("a", "secret")};
    f.write(first);
    test_plugin_session session{&f.rec};
    REQUIRE(submit(&session, PASSPHRASE) == KBL_INVOKE_KEEP_SHOWN);

    const totp_entry second[] = {test_totp_entry("a", "secret"), test_totp_entry("b", "secret")};
    f.write(second);
    query(&session);
    CHECK(titles(f.rec) == std::vector<std::string>{"a", "b"});

    f.header = test_totp_header();
    f.write(second);
    query(&session);
    CHECK(shows_unlock(f.rec));
    CHECK(f.rec.diagnostics.empty());
}

TEST_CASE("totp: a removed file locks and is reported", "[plugins][totp]") {
    fixture f;
    const totp_entry entries[] = {test_totp_entry("a", "secret")};
    f.write(entries);
    test_plugin_session session{&f.rec};
    REQUIRE(submit(&session, PASSPHRASE) == KBL_INVOKE_KEEP_SHOWN);

    REQUIRE(::unlink(f.database.c_str()) == 0);
    query(&session);
    CHECK(f.rec.items.empty());
    CHECK(f.rec.diagnostics.size() == 1);

    f.write(entries);
    query(&session);
    CHECK(shows_unlock(f.rec));
}

TEST_CASE("totp: the key lives lock_after_seconds after the unlock", "[plugins][totp]") {
    fixture f{{{"lock_after_seconds", "1"}}};
    const totp_entry entries[] = {test_totp_entry("a", "secret")};
    f.write(entries);
    test_plugin_session session{&f.rec};
    REQUIRE(submit(&session, PASSPHRASE) == KBL_INVOKE_KEEP_SHOWN);
    query(&session);
    CHECK(titles(f.rec) == std::vector<std::string>{"a"});

    std::this_thread::sleep_for(std::chrono::milliseconds{1100});
    query(&session);
    CHECK(shows_unlock(f.rec));
}
