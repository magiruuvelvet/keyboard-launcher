#include "core/results.h"
#include "core/str.h"
#include "core/types.h"
#include "test_plugin.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using settings_list = std::vector<std::pair<std::string, std::string>>;

// a recorder whose config directory holds connections.yaml with the given content
struct connections_file final {
    test_scratch_dir dir;
    test_recorder rec;

    explicit connections_file(std::string_view yaml, settings_list extra = {}) {
        test_write_file(str_path_join(this->dir.path, "connections.yaml"), yaml);
        this->rec.plugin = "freerdp";
        this->rec.config_dir = this->dir.path;
        this->rec.settings = std::move(extra);
        this->rec.settings.emplace_back("file", "connections.yaml");
    }
};

bool refused(std::string_view yaml, settings_list extra = {}) {
    connections_file file{yaml, std::move(extra)};
    return test_plugin_create_fails(&file.rec);
}

std::vector<result_item> run(std::string_view yaml, std::optional<std::string_view> filter, settings_list extra = {}) {
    connections_file file{yaml, std::move(extra)};
    test_run_plugin_query(&file.rec, filter);
    CHECK(file.rec.layout == section_layout::list);
    return std::move(file.rec.items);
}

std::string one_connection(std::string_view argv) {
    return "connections:\n  - name: \"pc\"\n    argv: " + std::string{argv} + "\n";
}

std::vector<std::string> titles_of(const std::vector<result_item> &items) {
    std::vector<std::string> titles;
    for (const result_item &item : items) {
        titles.push_back(item.title);
    }
    return titles;
}

constexpr std::string_view THREE_CONNECTIONS = "connections:\n"
                                               "  - name: \"work-pc\"\n"
                                               "    argv: [\"xfreerdp\", \"/v:10.0.0.5\", \"/u:me\", \"/p:secret\"]\n"
                                               "  - name: \"lab\"\n"
                                               "    argv: [\"wlfreerdp\", \"/v:lab.lan\"]\n"
                                               "  - name: \"backup\"\n"
                                               "    argv: [\"sdl-freerdp\", \"/u:\", \"/v:nas:3390\"]\n";

} // namespace

TEST_CASE("freerdp: create refuses invalid settings and connection files", "[plugins][freerdp]") {
    CHECK(refused("connections: []\nextra: 1\n"));
    CHECK(refused("{}\n"));
    CHECK(refused("connections:\n  - name: \"pc\"\n    argv: [\"xfreerdp\", \"/v:h\"]\n    description: \"x\"\n"));
    CHECK(refused(
        "connections:\n  - name: \"pc\"\n    argv: [\"xfreerdp\", \"/v:a\"]\n"
        "  - name: \"pc\"\n    argv: [\"xfreerdp\", \"/v:b\"]\n"));
    CHECK(refused("connections:\n  - name: \"pc\"\n"));
    CHECK(refused(one_connection("[]")));
    CHECK(refused(one_connection("[\"myxfreerdp\", \"/v:h\"]")));
    CHECK(refused(one_connection("[\"xfreerdp33\", \"/v:h\"]")));
    CHECK(refused(one_connection("[\"xfreerdp\", \"/u:me\"]")));
    CHECK(refused(one_connection("[\"xfreerdp\", \"/v:\"]")));
    CHECK(refused(one_connection("[\"xfreerdp\", \"/v:a\", \"/v:b\"]")));
    CHECK(refused(one_connection("[\"xfreerdp\", \"/v:h\", \"/u:a\", \"/u:b\"]")));
    CHECK(refused(one_connection("[\"xfreerdp\", \"/V:h\"]")));
    CHECK(refused(one_connection("[\"xfreerdp\", \"/v:h\"]"), {{"icon", ""}}));

    test_recorder rec;
    rec.plugin = "freerdp";
    CHECK(test_plugin_create_fails(&rec));
    rec.settings.emplace_back("file", "missing.yaml");
    CHECK(test_plugin_create_fails(&rec));
}

TEST_CASE("freerdp: every FreeRDP client name is accepted, with a directory and a 3 suffix", "[plugins][freerdp]") {
    for (const std::string_view program :
        {"xfreerdp", "/usr/bin/xfreerdp3", "wlfreerdp3", "sdl-freerdp", "sdl2-freerdp3", "./sdl3-freerdp"}) {
        INFO(program);
        CHECK_FALSE(refused(one_connection("[\"" + std::string{program} + "\", \"/v:h\"]")));
    }
}

TEST_CASE("freerdp: items show name and user@host in file order", "[plugins][freerdp]") {
    const std::vector<result_item> items = run(THREE_CONNECTIONS, std::nullopt);
    REQUIRE(items.size() == 3);
    CHECK(items[0].key == "work-pc");
    CHECK(items[0].title == "work-pc");
    CHECK(items[0].subtitle == "me@10.0.0.5 (\xE2\x9A\xBF)");
    CHECK(items[1].title == "lab");
    CHECK(items[1].subtitle == "lab.lan");
    CHECK(items[2].title == "backup");
    CHECK(items[2].subtitle == "nas:3390");
    CHECK(items[0].completion.empty());
}

TEST_CASE("freerdp: the filter reads name and user@host but not the password hint", "[plugins][freerdp]") {
    CHECK(titles_of(run(THREE_CONNECTIONS, "LAB")) == std::vector<std::string>{"lab"});
    CHECK(titles_of(run(THREE_CONNECTIONS, "me@10")) == std::vector<std::string>{"work-pc"});
    CHECK(titles_of(run(THREE_CONNECTIONS, "work 10.0")) == std::vector<std::string>{"work-pc"});
    CHECK(run(THREE_CONNECTIONS, "\xE2\x9A\xBF").empty());
    CHECK(run(THREE_CONNECTIONS, "secret").empty());
    CHECK(run(THREE_CONNECTIONS, "").size() == 3);
}

TEST_CASE("freerdp: every item carries the icon setting's image", "[plugins][freerdp]") {
    const std::string yaml = one_connection("[\"xfreerdp\", \"/v:h\"]");
    const auto image_for = [&yaml](settings_list extra) {
        const std::vector<result_item> items = run(yaml, std::nullopt, std::move(extra));
        REQUIRE(items.size() == 1);
        return items[0].image;
    };
    CHECK(image_for({}) == item_image{image_kind::icon, "preferences-desktop-remote-desktop"});
    CHECK(image_for({{"icon", "network-server"}}) == item_image{image_kind::icon, "network-server"});
    CHECK(image_for({{"icon", "~/icons/rdp.png"}}) == item_image{image_kind::file, "/home/user/icons/rdp.png"});

    connections_file file{yaml, {{"icon", "icons/rdp.png"}}};
    test_run_plugin_query(&file.rec, std::nullopt);
    REQUIRE(file.rec.items.size() == 1);
    CHECK(file.rec.items[0].image == item_image{image_kind::file, file.dir.path + "/icons/rdp.png"});
}

TEST_CASE("freerdp: connect spawns argv, copy command copies it shell-quoted", "[plugins][freerdp]") {
    const std::vector<result_item> items =
        run(one_connection("[\"xfreerdp\", \"/v:h\", \"/u:me\", \"/p:it's secret\", \"\", \"/size:1920x1080\"]"),
            std::nullopt);
    REQUIRE(items.size() == 1);
    REQUIRE(items[0].actions.size() == 2);

    const result_action &connect = items[0].actions[0];
    CHECK(connect.label == "Connect");
    CHECK(connect.kind == action_kind::spawn);
    CHECK(
        connect.args == std::vector<std::string>{"xfreerdp", "/v:h", "/u:me", "/p:it's secret", "", "/size:1920x1080"});

    const result_action &copy = items[0].actions[1];
    CHECK(copy.label == "Copy command");
    CHECK(copy.kind == action_kind::copy);
    CHECK(copy.sensitive);
    CHECK(copy.args == std::vector<std::string>{"xfreerdp /v:h /u:me '/p:it'\\''s secret' '' /size:1920x1080"});

    const std::vector<result_item> without_password = run(one_connection("[\"xfreerdp\", \"/v:h\"]"), std::nullopt);
    REQUIRE(without_password.size() == 1);
    CHECK_FALSE(without_password[0].actions.at(1).sensitive);
}
