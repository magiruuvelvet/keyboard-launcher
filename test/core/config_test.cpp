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

#include <algorithm>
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

std::vector<u32> diagnostic_lines(const parsed &p) {
    std::vector<u32> lines;
    for (const config_diagnostic &d : p.diagnostics) {
        lines.push_back(d.line);
    }
    std::sort(lines.begin(), lines.end());
    return lines;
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
    }
}

TEST_CASE("config: title and item cap fallbacks", "[config]") {
    const parsed p = parse(R"yaml(limits:
  items_per_section: 50
instances:
  - name: "a"
    plugin: "p"
    triggers: [{match: any}]
  - name: "b"
    plugin: "p"
    max_items: 500
    triggers: [{match: any}]
)yaml");

    INFO(dump(p));
    REQUIRE(p.diagnostics.empty());
    REQUIRE(p.cfg.instances.size() == 2);
    CHECK(p.cfg.instances[0].title == "a");
    CHECK(config_item_cap(p.cfg, p.cfg.instances[0]) == 50);
    CHECK(config_item_cap(p.cfg, p.cfg.instances[1]) == 500);
}

TEST_CASE("config: scalar, list, empty and null settings", "[config]") {
    const parsed p = parse(R"yaml(instances:
  - name: "a"
    plugin: "p"
    triggers: [{match: any}]
    settings:
      list: ["~/x", "/y"]
      scalar: mpv
      empty: ""
      unset:
      none: []
)yaml");

    INFO(dump(p));
    REQUIRE(p.diagnostics.empty());
    REQUIRE(p.cfg.instances.size() == 1);
    const std::vector<config_setting> &settings = p.cfg.instances[0].settings;
    REQUIRE(settings.size() == 4);
    CHECK(settings[0].values == std::vector<std::string>{"~/x", "/y"});
    CHECK(settings[1].values == std::vector<std::string>{"mpv"});
    CHECK(settings[2].values == std::vector<std::string>{""});
    CHECK(settings[3].key == "none");
    CHECK(settings[3].values.empty());
}

TEST_CASE("config: syntax error is the only diagnostic", "[config]") {
    const parsed p = parse("window:\n  width: 1\n  top: [0.5\ninstances: 3\n");
    INFO(dump(p));
    REQUIRE(p.diagnostics.size() == 1);
    CHECK(p.diagnostics[0].line >= 3);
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
    CHECK(diagnostic_lines(p) == std::vector<u32>{2, 3, 4, 6, 7, 8, 10, 14, 16});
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
    }
    SECTION("rejected forms") {
        for (const std::string_view value : {"-1", "+5", "1e3", "0x10", "1.5", "", "null", "abc", "[1]", "{a: 1}"}) {
            const parsed p = parse(std::string{"window:\n  width: "} + std::string{value} + "\n");
            INFO(value);
            CHECK(diagnostic_lines(p) == std::vector<u32>{2});
        }
        for (const std::string_view value : {"-0.1", "1e-1", "1.0.0", ".", "nan", "inf", "1.0000001"}) {
            const parsed p = parse(std::string{"window:\n  top: "} + std::string{value} + "\n");
            INFO(value);
            CHECK(diagnostic_lines(p) == std::vector<u32>{2});
        }
        for (const std::string_view value : {"True", "TRUE", "yes", "on", "1", "", "null"}) {
            const parsed p = parse(std::string{"mouse:\n  middle_click_paste: "} + std::string{value} + "\n");
            INFO(value);
            CHECK(diagnostic_lines(p) == std::vector<u32>{2});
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
    }
    for (const std::string_view value : {"wayland", "XCB", "", "null", "[xcb]"}) {
        const parsed p = parse(std::string{"interface:\n  backend: "} + std::string{value} + "\n");
        INFO(value);
        CHECK(diagnostic_lines(p) == std::vector<u32>{2});
    }
}

TEST_CASE("config: language is auto or a canonicalized tag", "[config]") {
    const parsed automatic = parse("language: auto\n");
    INFO(dump(automatic));
    CHECK(automatic.diagnostics.empty());
    CHECK(automatic.cfg.language.empty());
    CHECK(parse("language: \"PT_br\"\n").cfg.language == "pt-BR");

    for (const std::string_view value : {"\"\"", "[de]", "de_DE.UTF-8", "Auto", "", "C"}) {
        const parsed p = parse(std::string{"language: "} + std::string{value} + "\n");
        INFO(value);
        CHECK(diagnostic_lines(p) == std::vector<u32>{1});
    }
}

TEST_CASE("config: null lists and mappings count as absent", "[config]") {
    const parsed p = parse("window:\nplugin_paths:\ninstances: ~\n");
    INFO(dump(p));
    CHECK(p.diagnostics.empty());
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
    CHECK(diagnostic_lines(p) == std::vector<u32>{2, 2, 2, 2, 3, 4, 5, 5, 7, 9, 10, 11, 15, 16, 18, 19, 20, 21, 22});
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
    CHECK(diagnostic_lines(p) == std::vector<u32>{6, 9, 11, 13});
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
    CHECK(diagnostic_lines(p) == std::vector<u32>{3, 4, 7});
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
    CHECK(diagnostic_lines(p) == std::vector<u32>{10, 12, 15});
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
    CHECK(diagnostic_lines(p) == std::vector<u32>{6, 8, 14, 16, 18, 19, 20, 21, 23});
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
    CHECK(diagnostic_lines(p) == std::vector<u32>{4});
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
    REQUIRE(diagnostics.size() == 1);
    CHECK(diagnostics[0].starts_with(path + ":7: "));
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
    CHECK(diagnostic_lines(p) == std::vector<u32>{8, 15});
}

TEST_CASE("config: anchors, aliases and merge keys", "[config]") {
    const parsed p = parse(R"(base: &base
  plugin: "p"
  triggers: [{match: any}]
)");
    CHECK(diagnostic_lines(p) == std::vector<u32>{1});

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
    CHECK(diagnostic_lines(parse("- a\n- b\n")) == std::vector<u32>{1});
    CHECK(diagnostic_lines(parse("plain\n")) == std::vector<u32>{1});
    CHECK(diagnostic_lines(parse("a: 1\n---\nb: 2\n")) == std::vector<u32>{3});
}

TEST_CASE("config: load from file", "[config]") {
    const test_scratch_dir scratch;
    const std::string path = paths_join(scratch.path, "config.yaml");
    config cfg;
    std::vector<std::string> diagnostics;

    CHECK_FALSE(config_load(path, "/home/u", test_privileged_table(), &cfg, &diagnostics));
    REQUIRE(diagnostics.size() == 1);
    CHECK(diagnostics[0].starts_with(path + ": "));

    diagnostics.clear();
    test_write_file(path, "window:\n  width: x\nwidth: 1\n");
    cfg.window_width = 1;
    CHECK_FALSE(config_load(path, "/home/u", test_privileged_table(), &cfg, &diagnostics));
    REQUIRE(diagnostics.size() == 2);
    CHECK(diagnostics[0].starts_with(path + ":2: "));
    CHECK(diagnostics[1].starts_with(path + ":3: "));
    CHECK(cfg.window_width == 1);

    diagnostics.clear();
    test_write_file(path, MINIMAL_INSTANCE);
    REQUIRE(config_load(path, "/home/u", test_privileged_table(), &cfg, &diagnostics));
    CHECK(diagnostics.empty());
    CHECK(cfg.instances.size() == 1);
}
