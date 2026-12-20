#include "core/config.h"
#include "core/paths.h"
#include "core/str.h"
#include "core/types.h"
#include "core/yaml_doc.h"
#include "plugin_abi.h"
#include "test_privileged.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <string>
#include <string_view>
#include <vector>

namespace {

struct parsed final {
    config cfg;
    std::vector<config_diagnostic> diagnostics;
};

parsed parse(std::string_view source) {
    parsed out;
    config_parse(source, "/home/u", test_privileged_table(), &out.cfg, &out.diagnostics);
    config_validate(out.cfg, test_privileged_table(), &out.diagnostics);
    return out;
}

std::string dump(const parsed &p) {
    std::string text;
    for (const config_diagnostic &d : p.diagnostics) {
        text += config_format_diagnostic("config.yaml", d);
        text += '\n';
    }
    return text;
}

bool has(const parsed &p, u32 line, std::string_view message) {
    for (const config_diagnostic &d : p.diagnostics) {
        if (d.line == line && d.message == message) {
            return true;
        }
    }
    return false;
}

constexpr std::string_view MINIMAL_INSTANCE = R"(
instances:
  - name: "a"
    plugin: "p"
    triggers:
      - match: "any"
)";

} // namespace

TEST_CASE("config: empty sources are valid", "[config]") {
    for (const std::string_view source : {"", "# only a comment\n", "---\n", "~\n"}) {
        const parsed p = parse(source);
        INFO(dump(p));
        CHECK(p.diagnostics.empty());
        CHECK(p.cfg.plugin_paths.empty());
        CHECK(p.cfg.instances.empty());
        CHECK(p.cfg.copy_hide_delay_ms == 0);
    }
}

TEST_CASE("config: full example", "[config]") {
    const parsed p = parse(R"yaml(window:
  width: 800
  max_height: 600
  top: 0.25
  hide_on_focus_loss: false
  hide_on_focus_loss_delay_ms: 150

mouse:
  pointer_events: false
  middle_click_paste: true

limits:
  items_per_section: 50

clipboard:
  sensitive_clear_seconds: 10
  copy_hide_delay_ms: 250

plugin_paths:
  - "~/.local/lib/keyboard-launcher/plugins"
  - /opt/kbl

instances:
  - name: "games"
    title: "Games"
    plugin: "desktop-entries"
    triggers:
      - match: "regex"
        pattern: "\\.(\\S*)"
    settings:
      directory: "~/Games/launchers"

  - name: "videos"
    plugin: "video-files"
    max_items: 500
    private_dir: "persistent"
    show_highlights: true
    triggers:
      - match: any
      - match: prefix
        pattern: "v "
    settings:
      roots:
        - "~/Videos"
        - "/mnt/media/films"
      player: mpv
      empty: ""
      unset:
      none: []
)yaml");

    INFO(dump(p));
    REQUIRE(p.diagnostics.empty());
    const config &cfg = p.cfg;
    CHECK(cfg.window_width == 800);
    CHECK(cfg.window_max_height == 600);
    CHECK(cfg.window_top == 0.25);
    CHECK(!cfg.hide_on_focus_loss);
    CHECK(cfg.hide_on_focus_loss_delay_ms == 150);
    CHECK(!cfg.pointer_events);
    CHECK(cfg.middle_click_paste);
    CHECK(cfg.items_per_section == 50);
    CHECK(cfg.sensitive_clear_seconds == 10);
    CHECK(cfg.copy_hide_delay_ms == 250);
    CHECK(cfg.plugin_paths == std::vector<std::string>{"/home/u/.local/lib/keyboard-launcher/plugins", "/opt/kbl"});
    REQUIRE(cfg.instances.size() == 2);

    const config_instance &games = cfg.instances[0];
    CHECK(games.name == "games");
    CHECK(games.title == "Games");
    CHECK(games.plugin == "desktop-entries");
    CHECK(games.private_dir == private_dir_kind::temporary);
    CHECK(!games.show_highlights);
    CHECK(config_item_cap(cfg, games) == 50);
    REQUIRE(games.triggers.size() == 1);
    CHECK(games.triggers[0].match == trigger_match::regex);
    CHECK(games.triggers[0].pattern == "\\.(\\S*)");
    REQUIRE(games.settings.size() == 1);
    CHECK(games.settings[0].key == "directory");
    CHECK(games.settings[0].values == std::vector<std::string>{"~/Games/launchers"});

    const config_instance &videos = cfg.instances[1];
    CHECK(videos.title == "videos");
    CHECK(videos.private_dir == private_dir_kind::persistent);
    CHECK(videos.show_highlights);
    CHECK(config_item_cap(cfg, videos) == 500);
    REQUIRE(videos.triggers.size() == 2);
    CHECK(videos.triggers[0].match == trigger_match::any);
    CHECK(videos.triggers[0].pattern.empty());
    CHECK(videos.triggers[1].match == trigger_match::prefix);
    CHECK(videos.triggers[1].pattern == "v ");
    REQUIRE(videos.settings.size() == 4);
    CHECK(videos.settings[0].values == std::vector<std::string>{"~/Videos", "/mnt/media/films"});
    CHECK(videos.settings[1].values == std::vector<std::string>{"mpv"});
    CHECK(videos.settings[2].values == std::vector<std::string>{""});
    // a null value is absent, an empty list is kept
    CHECK(videos.settings[3].key == "none");
    CHECK(videos.settings[3].values.empty());
}

TEST_CASE("config: syntax error is the only diagnostic", "[config]") {
    const parsed p = parse("window:\n  width: 1\n  top: [0.5\ninstances: 3\n");
    INFO(dump(p));
    REQUIRE(p.diagnostics.size() == 1);
    CHECK(p.diagnostics[0].line >= 3);
    CHECK(p.diagnostics[0].message.starts_with("invalid YAML: "));
}

TEST_CASE("config: every structural error is reported with its line", "[config]") {
    const parsed p = parse(R"(window:
  width: 0
  height: 3
  top: 1.5
limits:
  items_per_section: 2147483648
clipboard: 5
colour: red
plugin_paths:
  - relative/dir
  - "~"
instances:
  - name: "a"
    tilte: "x"
    plugin: "p"
    plugin: "q"
    triggers:
      - match: any
)");

    INFO(dump(p));
    CHECK(has(p, 2, "window.width: expected an integer from 1 to 2147483647"));
    CHECK(has(p, 3, "window: unknown key 'height'"));
    CHECK(has(p, 4, "window.top: expected a number from 0 to 1"));
    CHECK(has(p, 6, "limits.items_per_section: expected an integer from 1 to 2147483647"));
    CHECK(has(p, 7, "clipboard: expected a mapping"));
    CHECK(has(p, 8, "unknown key 'colour'"));
    CHECK(has(p, 10, "plugin_paths[0]: must be an absolute path"));
    CHECK(has(p, 14, "instances[0]: unknown key 'tilte'"));
    CHECK(has(p, 16, "instances[0]: duplicate key 'plugin'"));
    CHECK(p.diagnostics.size() == 9);
    CHECK(p.cfg.plugin_paths == std::vector<std::string>{"/home/u"});
}

TEST_CASE("config: value formats", "[config]") {
    SECTION("numbers") {
        const parsed p = parse("window:\n  top: .5\n  width: 0720\n");
        INFO(dump(p));
        CHECK(p.diagnostics.empty());
        CHECK(p.cfg.window_top == 0.5);
        CHECK(p.cfg.window_width == 720);
    }
    SECTION("bounds") {
        CHECK(parse("window:\n  top: 0\n").cfg.window_top == 0.0);
        CHECK(parse("window:\n  top: 1.000\n").cfg.window_top == 1.0);
        CHECK(parse("window:\n  width: 2147483647\n").cfg.window_width == 2147483647);
        const parsed zero = parse("clipboard:\n  copy_hide_delay_ms: 0\n");
        INFO(dump(zero));
        CHECK(zero.diagnostics.empty());
        CHECK(zero.cfg.copy_hide_delay_ms == 0);
        CHECK(has(parse("window:\n  width: 0\n"), 2, "window.width: expected an integer from 1 to 2147483647"));
    }
    SECTION("rejected forms") {
        for (const std::string_view value : {"-1", "+5", "1e3", "0x10", "1.5", "", "null", "abc", "[1]", "{a: 1}"}) {
            const parsed p = parse(std::string{"window:\n  width: "} + std::string{value} + "\n");
            INFO(value);
            CHECK(has(p, 2, "window.width: expected an integer from 1 to 2147483647"));
        }
        for (const std::string_view value : {"-0.1", "1e-1", "1.0.0", ".", "nan", "inf", "1.0000001"}) {
            const parsed p = parse(std::string{"window:\n  top: "} + std::string{value} + "\n");
            INFO(value);
            CHECK(has(p, 2, "window.top: expected a number from 0 to 1"));
        }
        for (const std::string_view value : {"True", "TRUE", "yes", "on", "1", "", "null"}) {
            const parsed p = parse(std::string{"mouse:\n  middle_click_paste: "} + std::string{value} + "\n");
            INFO(value);
            CHECK(has(p, 2, "mouse.middle_click_paste: expected true or false"));
        }
    }
    SECTION("quoted values are strings") {
        const parsed p = parse(R"(window:
  width: "800"
instances:
  - name: "a"
    title: "null"
    plugin: p
    triggers: [{match: any}]
)");
        INFO(dump(p));
        CHECK(p.diagnostics.empty());
        CHECK(p.cfg.window_width == 800);
        REQUIRE(p.cfg.instances.size() == 1);
        CHECK(p.cfg.instances[0].title == "null");
    }
}

TEST_CASE("config: interface.backend is auto or xcb", "[config]") {
    for (const std::string_view value : {"auto", "xcb"}) {
        const parsed p = parse(std::string{"interface:\n  backend: "} + std::string{value} + "\n");
        INFO(dump(p));
        CHECK(p.diagnostics.empty());
        CHECK(p.cfg.interface_backend == value);
    }
    for (const std::string_view value : {"wayland", "XCB", "", "null", "[xcb]"}) {
        const parsed p = parse(std::string{"interface:\n  backend: "} + std::string{value} + "\n");
        INFO(value);
        CHECK(has(p, 2, "interface.backend: expected one of auto, xcb"));
    }
}

TEST_CASE("config: language is auto or a canonicalized tag", "[config]") {
    CHECK(parse("").cfg.language.empty());
    CHECK(parse("language: auto\n").cfg.language.empty());
    CHECK(parse("language: \"PT_br\"\n").cfg.language == "pt-BR");

    for (const std::string_view value : {"\"\"", "[de]", "de_DE.UTF-8", "Auto", "", "C"}) {
        const parsed p = parse(std::string{"language: "} + std::string{value} + "\n");
        INFO(value);
        CHECK(has(p, 1, "language: expected auto or a language tag such as de or pt-BR"));
        CHECK(p.diagnostics.size() == 1);
    }
}

TEST_CASE("config: null lists and mappings count as absent", "[config]") {
    const parsed p = parse("window:\nplugin_paths:\ninstances: ~\n");
    INFO(dump(p));
    CHECK(p.diagnostics.empty());
    CHECK(p.cfg.instances.empty());
}

TEST_CASE("config: instance fields", "[config]") {
    const parsed p = parse(R"(instances:
  - title: ""
    max_items: 0
    private_dir: shared
  - name: "Bad Name"
    plugin: "lib/evil"
    triggers: []
  - name: "ok"
    plugin: "test."
    triggers: {match: any}
  - name: "ok"
    plugin: "p"
    triggers:
      - match: any
        pattern: "x"
      - match: prefix
      - match: regex
        pattern: ""
      - match: glob
      - pattern: "y"
      - "any"
  - 42
)");

    INFO(dump(p));
    CHECK(has(p, 2, "instances[0]: missing key 'name'"));
    CHECK(has(p, 2, "instances[0]: missing key 'plugin'"));
    CHECK(has(p, 2, "instances[0].title: must not be empty"));
    CHECK(has(p, 2, "instances[0].triggers: needs at least one entry"));
    CHECK(has(p, 3, "instances[0].max_items: expected an integer from 1 to 2147483647"));
    CHECK(has(p, 4, "instances[0].private_dir: expected one of temporary, persistent"));
    CHECK(has(p, 5, "instances[1].name: must match [a-z0-9_-]+"));
    CHECK(has(p, 5, "instances[1].plugin: must be a base name without '/'"));
    CHECK(has(p, 7, "instances[1].triggers: needs at least one entry"));
    CHECK(has(p, 9, "instances[2].plugin: 'test.' needs a name after the '.'"));
    CHECK(has(p, 10, "instances[2].triggers: expected a list"));
    CHECK(has(p, 11, "instances[3].name: 'ok' is already used by instances[2]"));
    CHECK(has(p, 15, "instances[3].triggers[0].pattern: not allowed for match 'any'"));
    CHECK(has(p, 16, "instances[3].triggers[1]: missing key 'pattern'"));
    CHECK(has(p, 18, "instances[3].triggers[2].pattern: must not be empty"));
    CHECK(has(p, 19, "instances[3].triggers[3].match: expected one of any, prefix, regex"));
    CHECK(has(p, 20, "instances[3].triggers[4]: missing key 'match'"));
    CHECK(has(p, 21, "instances[3].triggers[5]: expected a mapping"));
    CHECK(has(p, 22, "instances[4]: expected a mapping"));
    CHECK(p.diagnostics.size() == 19);
}

TEST_CASE("config: settings", "[config]") {
    const parsed p = parse(R"(instances:
  - name: "a"
    plugin: "p"
    triggers: [{match: any}]
    settings:
      nested:
        deep: 1
      list_of_lists:
        - [1, 2]
      list_with_null:
        - ~
      key: 1
      key: 2
)");

    INFO(dump(p));
    CHECK(has(p, 6, "instances[0].settings.nested: nested mappings are not allowed"));
    CHECK(has(p, 9, "instances[0].settings.list_of_lists[0]: expected a string"));
    CHECK(has(p, 11, "instances[0].settings.list_with_null[0]: expected a string"));
    CHECK(has(p, 13, "instances[0].settings: duplicate key 'key'"));
    CHECK(p.diagnostics.size() == 4);
}

TEST_CASE("config: strings must be UTF-8 without NUL", "[config]") {
    // raw bytes, since YAML's own \x escape would produce a valid code point
    const parsed p = parse(
        "instances:\n"
        "  - name: \"a\"\n"
        "    title: \"\xff\"\n"
        "    plugin: \"p\\0q\"\n"
        "    triggers: [{match: any}]\n"
        "    settings:\n"
        "      \"\xfe\": x\n");

    INFO(dump(p));
    CHECK(has(p, 3, "instances[0].title: invalid UTF-8"));
    CHECK(has(p, 4, "instances[0].plugin: contains a NUL byte"));
    CHECK(has(p, 7, "instances[0].settings.\xfe: invalid UTF-8"));
}

TEST_CASE("config: only regex triggers take a completion", "[config]") {
    const parsed p = parse(R"yaml(instances:
  - name: "a"
    plugin: "p"
    triggers:
      - match: regex
        pattern: "u\\+(.*)"
        completion: "U+"
      - match: prefix
        pattern: "u:"
        completion: "u:"
      - match: any
        completion: "x"
      - match: regex
        pattern: "v(.*)"
        completion: ""
)yaml");

    INFO(dump(p));
    REQUIRE(p.cfg.instances.size() == 1);
    CHECK(p.cfg.instances[0].triggers[0].completion == "U+");
    CHECK(has(p, 10, "instances[0].triggers[1].completion: not allowed for match 'prefix'"));
    CHECK(has(p, 12, "instances[0].triggers[2].completion: not allowed for match 'any'"));
    CHECK(has(p, 15, "instances[0].triggers[3].completion: must not be empty"));
    CHECK(p.diagnostics.size() == 3);
}

TEST_CASE("config: builtin triggers and commands", "[config]") {
    const parsed p = parse(R"yaml(instances:
  - name: "a"
    plugin: "builtin"
    triggers:
      - match: any
      - match: prefix
        pattern: "?"
      - match: regex
        pattern: "help(.*)"
    settings:
      commands:
        - command: "help"
          alias: "?"
        - command: "exit"
        - command: "quit"
          shortcut: "q"
        - command: "reload"
          alias: ""
        - command: "help"
        - alias: "x"
      other: 1
  - name: "b"
    plugin: "builtin.quit"
    triggers: [{match: any}]
)yaml");

    INFO(dump(p));
    CHECK(has(p, 6, "instances[0].triggers[1].match: builtin accepts only any"));
    CHECK(has(p, 8, "instances[0].triggers[2].match: builtin accepts only any"));
    CHECK(has(p, 14, "instances[0].settings.commands[1].command: expected one of help, quit, reload"));
    CHECK(has(p, 16, "instances[0].settings.commands[2]: unknown key 'shortcut'"));
    CHECK(has(p, 18, "instances[0].settings.commands[3].alias: must not be empty"));
    CHECK(has(p, 19, "instances[0].settings.commands[4].command: 'help' is already listed by settings.commands[0]"));
    CHECK(has(p, 20, "instances[0].settings.commands[5]: missing key 'command'"));
    CHECK(has(p, 21, "instances[0].settings: unknown key 'other'"));
    CHECK(has(p, 23, "instances[1].plugin: unknown builtin 'builtin.quit', builtin takes its commands as settings"));
    CHECK(p.diagnostics.size() == 9);
}

TEST_CASE("config: builtin without commands", "[config]") {
    const parsed p = parse(R"yaml(instances:
  - name: "a"
    plugin: "builtin"
    triggers: [{match: any}]
  - name: "b"
    plugin: "builtin"
    triggers: [{match: any}]
    settings:
      commands:
)yaml");

    INFO(dump(p));
    CHECK(p.diagnostics.empty());
}

TEST_CASE("config: a privileged plugin refuses a value it covers on the plugin line", "[config]") {
    const parsed p = parse(R"yaml(instances:
  - name: "a"
    triggers: [{match: any}]
    plugin: "test.refuse"
  - name: "b"
    plugin: "tester"
    triggers: [{match: any}]
)yaml");

    INFO(dump(p));
    // a value merely starting with a root is a library base name
    CHECK(has(p, 4, "instances[0].plugin: refused"));
    CHECK(p.diagnostics.size() == 1);
}

TEST_CASE("config: a privileged plugin's settings are a tree it validates", "[config]") {
    const parsed p = parse(R"yaml(instances:
  - name: "a"
    plugin: "test.x"
    triggers: [{match: any}]
    settings:
      ok:
        nested:
          - [1, ~]
        quoted: ""
        unset:
  - name: "b"
    plugin: "test"
    triggers: [{match: any}]
)yaml");

    INFO(dump(p));
    REQUIRE(p.diagnostics.empty());
    REQUIRE(p.cfg.instances.size() == 2);
    const config_instance &a = p.cfg.instances[0];
    CHECK(a.settings.empty());
    const kbl_yaml_doc *doc = a.settings_doc.get();

    const auto child = [doc](const kbl_yaml_node &parent, u32 index) {
        kbl_yaml_node out{};
        REQUIRE(index < parent.count);
        REQUIRE(yaml_doc_node(doc, parent.first_child + index, &out));
        return out;
    };
    kbl_yaml_node root{};
    REQUIRE(yaml_doc_node(doc, 0, &root));
    CHECK(root.kind == KBL_YAML_MAPPING);
    const kbl_yaml_node ok = child(root, 0);
    CHECK(str_view(ok.key) == "ok");
    CHECK(ok.line == 6);
    CHECK(ok.kind == KBL_YAML_MAPPING);
    const kbl_yaml_node inner = child(child(ok, 0), 0);
    CHECK(inner.kind == KBL_YAML_SEQUENCE);
    CHECK(inner.line == 8);
    CHECK(child(inner, 1).kind == KBL_YAML_NULL);
    CHECK(child(ok, 1).kind == KBL_YAML_SCALAR);
    CHECK(child(ok, 2).kind == KBL_YAML_NULL);

    kbl_yaml_node absent{};
    REQUIRE(yaml_doc_node(p.cfg.instances[1].settings_doc.get(), 0, &absent));
    CHECK(absent.kind == KBL_YAML_NULL);
}

TEST_CASE("config: a privileged plugin's diagnostics fail the load", "[config]") {
    const test_scratch_dir scratch;
    const std::string path = paths_join(scratch.path, "config.yaml");
    test_write_file(path, R"yaml(instances:
  - name: "a"
    plugin: "test"
    triggers: [{match: any}]
    settings:
      ok: 1
      bad: 2
)yaml");

    config cfg;
    std::vector<std::string> diagnostics;
    CHECK_FALSE(config_load(path, "/home/u", test_privileged_table(), &cfg, &diagnostics));
    CHECK(diagnostics == std::vector<std::string>{path + ":7: instances[0].settings: unknown key 'bad'"});
    CHECK(cfg.instances.empty());
}

TEST_CASE("config: an invalid file still yields its interface backend", "[config]") {
    const std::string_view other = INTERFACE_BACKEND_NAMES[0] == INTERFACE_BACKEND_DEFAULT ? INTERFACE_BACKEND_NAMES[1]
                                                                                           : INTERFACE_BACKEND_NAMES[0];
    const test_scratch_dir scratch;
    const std::string path = paths_join(scratch.path, "config.yaml");
    test_write_file(
        path, fmt::format(
                  R"yaml(interface:
  backend: "{}"
instances:
  - name: "a"
    plugin: "builtin.quit"
    triggers: [{{match: any}}]
)yaml",
                  other));

    config cfg;
    std::vector<std::string> diagnostics;
    CHECK_FALSE(config_load(path, "/home/u", test_privileged_table(), &cfg, &diagnostics));
    CHECK(cfg.interface_backend == other);
    CHECK(cfg.instances.empty());
}

TEST_CASE("config: invalid regex patterns", "[config]") {
    const parsed p = parse(R"yaml(instances:
  - name: "a"
    plugin: "p"
    triggers:
      - match: regex
        pattern: "ok(.*)"
      - match: regex
        pattern: "(open"
      - match: prefix
        pattern: "(open"
  - name: "b"
    plugin: "p"
    triggers:
      - match: regex
        pattern: "x)"
)yaml");

    INFO(dump(p));
    REQUIRE(p.diagnostics.size() == 2);
    CHECK(p.diagnostics[0].line == 8);
    CHECK(p.diagnostics[0].message.starts_with("instances[0].triggers[1].pattern: invalid regex at offset 5: "));
    CHECK(p.diagnostics[1].line == 15);
    CHECK(p.diagnostics[1].message.starts_with("instances[1].triggers[0].pattern: invalid regex at offset 2: "));
}

TEST_CASE("config: anchors, aliases and merge keys", "[config]") {
    const parsed p = parse(R"(base: &base
  plugin: "p"
  triggers: [{match: any}]
)");
    CHECK(has(p, 1, "unknown key 'base'"));

    const parsed merged = parse(R"(instances:
  - &first
    name: "a"
    plugin: "p"
    triggers: [{match: any}]
  - <<: *first
    name: "b"
)");

    INFO(dump(merged));
    CHECK(merged.diagnostics.empty());
    REQUIRE(merged.cfg.instances.size() == 2);
    CHECK(merged.cfg.instances[1].name == "b");
    CHECK(merged.cfg.instances[1].plugin == "p");
    CHECK(merged.cfg.instances[1].triggers.size() == 1);
}

TEST_CASE("config: top level shape", "[config]") {
    CHECK(has(parse("- a\n- b\n"), 1, "expected a mapping at the top level"));
    CHECK(has(parse("plain\n"), 1, "expected a mapping at the top level"));
    CHECK(has(parse("a: 1\n---\nb: 2\n"), 3, "expected a single YAML document"));
}

TEST_CASE("config: load from file", "[config]") {
    const test_scratch_dir scratch;
    const std::string path = paths_join(scratch.path, "config.yaml");
    config cfg;
    std::vector<std::string> diagnostics;

    CHECK_FALSE(config_load(path, "/home/u", test_privileged_table(), &cfg, &diagnostics));
    CHECK(diagnostics == std::vector<std::string>{path + ": not found"});

    diagnostics.clear();
    test_write_file(path, "window:\n  width: x\nwidth: 1\n");
    cfg.window_width = 1;
    CHECK_FALSE(config_load(path, "/home/u", test_privileged_table(), &cfg, &diagnostics));
    CHECK(
        diagnostics == std::vector<std::string>{
                           path + ":2: window.width: expected an integer from 1 to 2147483647",
                           path + ":3: unknown key 'width'",
                       });
    CHECK(cfg.window_width == 1);

    diagnostics.clear();
    test_write_file(path, MINIMAL_INSTANCE);
    REQUIRE(config_load(path, "/home/u", test_privileged_table(), &cfg, &diagnostics));
    CHECK(diagnostics.empty());
    CHECK(cfg.instances.size() == 1);
}
