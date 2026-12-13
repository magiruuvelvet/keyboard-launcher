#include "core/paths.h"
#include "core/types.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// QML files only declare the GUI: no functions, no signal handlers, no JavaScript imports and no
// ECMAScript globals

namespace {

// ECMAScript built-in objects and global functions, plus the console QML adds
constexpr std::string_view JS_GLOBALS[] = {
    "Array",
    "Boolean",
    "Date",
    "JSON",
    "Math",
    "Number",
    "Object",
    "Promise",
    "Reflect",
    "RegExp",
    "String",
    "Symbol",
    "console",
    "decodeURIComponent",
    "encodeURIComponent",
    "eval",
    "isFinite",
    "isNaN",
    "parseFloat",
    "parseInt",
};

enum class qml_token_kind {
    identifier,
    string, // text holds the contents without the quotes
    punct,  // a single character
};

struct qml_token final {
    qml_token_kind kind = qml_token_kind::punct;
    std::string_view text;
    u32 line = 1;
};

bool is_identifier_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}

bool is_identifier_part(char c) {
    return is_identifier_start(c) || (c >= '0' && c <= '9');
}

// comments are dropped, which keeps words inside them from counting
void qml_tokens(std::string_view src, std::vector<qml_token> *out) {
    out->clear();
    u32 line = 1;
    std::size_t i = 0;
    const auto skip_to = [&](std::size_t end) {
        for (; i < end && i < src.size(); ++i) {
            line += src[i] == '\n' ? 1 : 0;
        }
    };

    while (i < src.size()) {
        const char c = src[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            skip_to(i + 1);
        } else if (src.substr(i, 2) == "//") {
            const std::size_t end = src.find('\n', i);
            skip_to(end == std::string_view::npos ? src.size() : end);
        } else if (src.substr(i, 2) == "/*") {
            const std::size_t end = src.find("*/", i + 2);
            skip_to(end == std::string_view::npos ? src.size() : end + 2);
        } else if (c == '"' || c == '\'' || c == '`') {
            const u32 start_line = line;
            const std::size_t start = i + 1;
            std::size_t end = start;
            while (end < src.size() && src[end] != c) {
                end += src[end] == '\\' ? 2 : 1;
            }
            end = end < src.size() ? end : src.size();
            out->push_back(qml_token{qml_token_kind::string, src.substr(start, end - start), start_line});
            skip_to(end + 1);
        } else if (is_identifier_start(c)) {
            std::size_t end = i + 1;
            while (end < src.size() && is_identifier_part(src[end])) {
                ++end;
            }
            out->push_back(qml_token{qml_token_kind::identifier, src.substr(i, end - i), line});
            i = end;
        } else {
            out->push_back(qml_token{qml_token_kind::punct, src.substr(i, 1), line});
            ++i;
        }
    }
}

bool is_punct(const std::vector<qml_token> &tokens, std::size_t at, char c) {
    return at < tokens.size() && tokens[at].kind == qml_token_kind::punct && tokens[at].text[0] == c;
}

// "line <n>: <rule>" per violation
std::vector<std::string> qml_violations(std::string_view src) {
    std::vector<qml_token> tokens;
    qml_tokens(src, &tokens);

    std::vector<std::string> out;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const qml_token &t = tokens[i];
        if (t.kind != qml_token_kind::identifier) {
            continue;
        }
        if (t.text == "function") {
            out.push_back(fmt::format("line {}: function", t.line));
        } else if (t.text.size() > 2 &&
                   t.text.starts_with("on") &&
                   t.text[2] >= 'A' &&
                   t.text[2] <= 'Z' &&
                   is_punct(tokens, i + 1, ':')) {
            out.push_back(fmt::format("line {}: signal handler {}", t.line, t.text));
        } else if (t.text == "import" &&
                   i + 1 < tokens.size() &&
                   tokens[i + 1].kind == qml_token_kind::string &&
                   (tokens[i + 1].text.ends_with(".js") || tokens[i + 1].text.ends_with(".mjs"))) {
            out.push_back(fmt::format("line {}: JavaScript import", t.line));
        } else if (std::ranges::find(JS_GLOBALS, t.text) != std::ranges::end(JS_GLOBALS) &&
                   !(i > 0 && is_punct(tokens, i - 1, '.'))) {
            // a member such as an enum value may share a global's name
            out.push_back(fmt::format("line {}: JavaScript global {}", t.line, t.text));
        }
    }
    return out;
}

} // namespace

TEST_CASE("qml rules: functions, signal handlers, JavaScript imports and globals are found", "[qml_rules]") {
    const std::vector<std::string> found = qml_violations(R"(import QtQuick
import "util.js" as Util
import "mod.mjs" as Mod
Item {
    function f() {}
    onWidthChanged: x = 1
    Component.onCompleted : {}
    Connections { function onClicked() {} }
    width: Math.min(a, b)
    property string s: JSON.stringify(x) + String(1)
    height: parseInt(t)
}
)");
    CHECK(
        found == std::vector<std::string>{
                     "line 2: JavaScript import",
                     "line 3: JavaScript import",
                     "line 5: function",
                     "line 6: signal handler onWidthChanged",
                     "line 7: signal handler onCompleted",
                     "line 8: function",
                     "line 9: JavaScript global Math",
                     "line 10: JavaScript global JSON",
                     "line 10: JavaScript global String",
                     "line 11: JavaScript global parseInt",
                 });

    // words in comments and strings, and names that only resemble the rules
    CHECK(qml_violations(R"qml(import QtQuick
import "components"
// function onClicked: import "a.js" Math.min
/* function
   onClicked: */
Item {
    property string a: "function onClicked: x Math.max(1, 2)"
    property string b: 'it\'s onTop: "a.js"'
    one: 1
    on: 2
    required property bool onTop
    inputMethodHints: Locale.Date
    property real mathematics: 1
}
)qml")
            .empty());
}

TEST_CASE("qml rules: the window's QML sources follow them", "[qml_rules]") {
    std::vector<std::string> names;
    REQUIRE(test_list_dir(KBD_LAUNCHER_TEST_QML_DIR, &names));

    u32 checked = 0;
    for (const std::string &name : names) {
        if (!name.ends_with(".qml")) {
            continue;
        }
        const std::optional<std::string> source = test_read_file(paths_join(KBD_LAUNCHER_TEST_QML_DIR, name));
        REQUIRE(source.has_value());
        INFO(name);
        CHECK(qml_violations(*source).empty());
        ++checked;
    }
    CHECK(checked > 0);
}
