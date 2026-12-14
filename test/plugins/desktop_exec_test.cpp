#include "plugins/desktop-entries/desktop_exec.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using argv = std::vector<std::string>;

struct exec_case final {
    std::string_view value; // as it stands in the file
    std::optional<argv> expected;
};

constexpr desktop_exec_fields FIELDS{"Fire Fox", "fire icon", "/apps/fire.desktop"};

void check_cases(const std::vector<exec_case> &cases, const desktop_exec_fields &fields = FIELDS) {
    for (const exec_case &c : cases) {
        INFO("Exec=" << c.value);
        argv out;
        const bool ok = desktop_exec_argv(c.value, fields, &out);
        REQUIRE(ok == c.expected.has_value());
        if (ok) {
            CHECK(out == *c.expected);
        }
    }
}

} // namespace

TEST_CASE("desktop exec: arguments split on unquoted spaces, tabs and newlines", "[plugins][desktop-entries]") {
    check_cases(
        {
            {"prog", argv{"prog"}},
            {"/usr/bin/prog --flag value", argv{"/usr/bin/prog", "--flag", "value"}},
            {"  prog \t a   b\t", argv{"prog", "a", "b"}},
            {R"(prog\na\n\nb)", argv{"prog", "a", "b"}},
        });
}

TEST_CASE("desktop exec: quoting forms alone and joined within one word", "[plugins][desktop-entries]") {
    check_cases(
        {
            {R"(prog "a b")", argv{"prog", "a b"}},
            {R"(prog 'a b')", argv{"prog", "a b"}},
            {R"(prog a\\ b "")", argv{"prog", "a b", ""}},
            {R"(prog '')", argv{"prog", ""}},
            {R"("my prog" x)", argv{"my prog", "x"}},
            {R"(prog a"b c"'d e'f)", argv{"prog", "ab cd ef"}},
            {R"(prog ""'')", argv{"prog", ""}},
        });
}

TEST_CASE("desktop exec: escapes inside and outside quotes", "[plugins][desktop-entries]") {
    check_cases(
        {
            {R"(sh -c "echo \\"x\\"")", argv{"sh", "-c", "echo \"x\""}},
            {R"(prog "\\$\\`\\\\")", argv{"prog", "$`\\"}},
            {R"(prog "\\a")", argv{"prog", "\\a"}},
            {R"(prog 'a"b\\c')", argv{"prog", "a\"b\\c"}},
            {R"(prog "it's")", argv{"prog", "it's"}},
            {R"(prog \\"a)", argv{"prog", "\"a"}},
            {R"(prog \\'a)", argv{"prog", "'a"}},
            {R"(prog a\\\\b)", argv{"prog", "a\\b"}},
        });
}

TEST_CASE("desktop exec: reserved characters stay literal", "[plugins][desktop-entries]") {
    check_cases(
        {
            {R"(prog ~ $HOME | ; * # > "$x" '`y`')", argv{"prog", "~", "$HOME", "|", ";", "*", "#", ">", "$x", "`y`"}},
        });
}

TEST_CASE("desktop exec: real-world command lines", "[plugins][desktop-entries]") {
    check_cases(
        {
            {R"(env WINEPREFIX="/home/u/.wine" wine C:\\\\a\\\\b.lnk)",
                argv{"env", "WINEPREFIX=/home/u/.wine", "wine", "C:\\a\\b.lnk"}},
            {R"(sh -c 'a; b')", argv{"sh", "-c", "a; b"}},
            {R"(sh -c "cd \\"$HOME/x y\\" && ./run")", argv{"sh", "-c", "cd \"$HOME/x y\" && ./run"}},
            {"/usr/bin/flatpak run --branch=stable --command=firefox --file-forwarding org.mozilla.firefox @@u %U @@",
                argv{"/usr/bin/flatpak", "run", "--branch=stable", "--command=firefox", "--file-forwarding",
                    "org.mozilla.firefox", "@@u", "@@"}},
            {"env BAMF_DESKTOP_FILE_HINT=/var/lib/snapd/desktop/applications/x_x.desktop /snap/bin/x %U",
                argv{"env", "BAMF_DESKTOP_FILE_HINT=/var/lib/snapd/desktop/applications/x_x.desktop", "/snap/bin/x"}},
        });
}

TEST_CASE("desktop exec: string escapes apply before unquoting", "[plugins][desktop-entries]") {
    check_cases(
        {
            {R"(prog "a\\\\b" c\\\\d)", argv{"prog", "a\\b", "c\\d"}},
            {R"(prog "a\sb")", argv{"prog", "a b"}},
            {R"(prog a\sb)", argv{"prog", "a", "b"}},
            {R"(prog\s\sa)", argv{"prog", "a"}},
        });
}

TEST_CASE("desktop exec: field codes", "[plugins][desktop-entries]") {
    check_cases(
        {
            {"prog %%", argv{"prog", "%"}},
            {"prog 100%% %%f %%%c", argv{"prog", "100%", "%f", "%Fire Fox"}},
            {"prog %f", argv{"prog"}},
            {"prog %F", argv{"prog"}},
            {"prog %u", argv{"prog"}},
            {"prog %U", argv{"prog"}},
            {"prog %d %D %n %N %v %m", argv{"prog"}},
            {"prog --open=%u", argv{"prog", "--open="}},
            {R"(prog "%f" '%d')", argv{"prog"}},
            {"prog %c", argv{"prog", "Fire Fox"}},
            {"prog --title=%c", argv{"prog", "--title=Fire Fox"}},
            {R"(prog "[%c]")", argv{"prog", "[Fire Fox]"}},
            {"prog %k", argv{"prog", "/apps/fire.desktop"}},
            {"prog %i", argv{"prog", "--icon", "fire icon"}},
            {R"(prog "%i" x)", argv{"prog", "--icon", "fire icon", "x"}},
            {R"(prog %d%n "" %v)", argv{"prog", ""}},
            {"%f prog", argv{"prog"}},
        });
}

TEST_CASE("desktop exec: replacements stay one argument and are not rescanned", "[plugins][desktop-entries]") {
    const desktop_exec_fields fields{"a \"b\" \\c' %f 100%", "", "/x y/%k.desktop"};
    check_cases(
        {
            {"prog %c %k", argv{"prog", "a \"b\" \\c' %f 100%", "/x y/%k.desktop"}},
            {"prog %i", argv{"prog"}},
        },
        fields);
}

TEST_CASE("desktop exec: invalid command lines", "[plugins][desktop-entries]") {
    check_cases(
        {
            {"", std::nullopt},
            {"  ", std::nullopt},
            {R"(prog "a)", std::nullopt},
            {R"(prog 'a)", std::nullopt},
            {R"(prog "a\\")", std::nullopt},
            {R"(prog a\\)", std::nullopt},
            {R"(prog a\)", std::nullopt},
            {"prog %", std::nullopt},
            {"prog %x", std::nullopt},
            {"prog %f %u", std::nullopt},
            {"prog %F%U", std::nullopt},
            {"prog --icon=%i", std::nullopt},
            {"%f", std::nullopt},
            {R"("" a)", std::nullopt},
        });
}
