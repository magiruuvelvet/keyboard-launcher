#pragma once

#include "core/types.h"
#include "plugin_abi.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// joins the parts of a subtitle, U+00B7 MIDDLE DOT between spaces
constexpr std::string_view STR_SUBTITLE_SEPARATOR = " \xC2\xB7 ";

constexpr kbl_str str_from(std::string_view view) {
    return kbl_str{view.data(), view.size()};
}

constexpr std::string_view str_view(kbl_str str) {
    return std::string_view{str.ptr, str.len};
}

constexpr bool str_ascii_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

constexpr bool str_ascii_digit(char c) {
    return c >= '0' && c <= '9';
}

constexpr bool str_ascii_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

constexpr char str_ascii_lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

constexpr char str_ascii_upper(char c) {
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

constexpr bool str_ascii_only(std::string_view text) {
    for (const char c : text) {
        if (static_cast<u8>(c) >= 0x80) {
            return false;
        }
    }
    return true;
}

// ASCII letters compare case-insensitively, all other bytes exactly
constexpr bool str_ascii_iequal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (str_ascii_lower(a[i]) != str_ascii_lower(b[i])) {
            return false;
        }
    }
    return true;
}

// the runs of text between ASCII whitespace
inline std::vector<std::string_view> str_words(std::string_view text) {
    std::vector<std::string_view> words;
    std::size_t pos = 0;
    while (pos < text.size()) {
        if (str_ascii_space(text[pos])) {
            ++pos;
            continue;
        }
        std::size_t end = pos;
        while (end < text.size() && !str_ascii_space(text[end])) {
            ++end;
        }
        words.push_back(text.substr(pos, end - pos));
        pos = end;
    }
    return words;
}

// without leading and trailing ASCII whitespace
constexpr std::string_view str_trim(std::string_view text) {
    while (!text.empty() && str_ascii_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && str_ascii_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

// a plugin's single-form message through the host's translate service. empty where the host
// refuses the message
inline std::string str_translate(
    const kbl_host *host, kbl_instance *instance, std::string_view text, std::span<const kbl_arg> args = {}) {
    kbl_message message{};
    message.singular = str_from(text);
    message.args = args.data();
    message.arg_count = static_cast<u32>(args.size());
    const std::size_t len = host->translate(instance, &message, nullptr, 0);
    std::string out(len, '\0');
    if (len > 0) {
        // the NUL lands on the terminator std::string keeps past its size
        host->translate(instance, &message, out.data(), len + 1);
    }
    return out;
}

// reports the translated text as a plugin diagnostic for generation and returns it
inline std::string str_diagnostic(
    const kbl_host *host, kbl_instance *instance, u64 generation, std::string_view text,
    std::span<const kbl_arg> args = {}) {
    std::string message = str_translate(host, instance, text, args);
    host->diagnostic(instance, generation, str_from(message));
    return message;
}

// str_diagnostic, and logs the text followed by cause unless that is empty
inline void str_report(
    const kbl_host *host, kbl_instance *instance, u64 generation, std::string_view text,
    std::span<const kbl_arg> args = {}, std::string_view cause = {}) {
    std::string line = str_diagnostic(host, instance, generation, text, args);
    if (!cause.empty()) {
        line.append(": ").append(cause);
    }
    host->log(instance, str_from(line));
}

// a path through the host's expand path service. empty where the host refuses the path
inline std::string str_expand_path(const kbl_host *host, kbl_instance *instance, std::string_view path) {
    const std::size_t len = host->expand_path(instance, str_from(path), nullptr, 0);
    std::string out(len, '\0');
    if (len > 0) {
        host->expand_path(instance, str_from(path), out.data(), len + 1);
    }
    return out;
}

// dir and a relative path below it
inline std::string str_path_join(std::string_view dir, std::string_view relative) {
    std::string out{dir};
    if (out.empty() || out.back() != '/') {
        out.push_back('/');
    }
    out.append(relative);
    return out;
}

// arg as one POSIX shell word: bare when made only of ASCII letters, digits and _@%+=:,./-,
// otherwise in single quotes with each ' as '\''
inline void str_append_shell_word(std::string *out, std::string_view arg) {
    constexpr std::string_view SAFE_PUNCTUATION = "_@%+=:,./-";
    const auto safe = [SAFE_PUNCTUATION](char c) {
        return str_ascii_alpha(c) || str_ascii_digit(c) || SAFE_PUNCTUATION.find(c) != std::string_view::npos;
    };
    bool bare = !arg.empty();
    for (const char c : arg) {
        bare = bare && safe(c);
    }
    if (bare) {
        out->append(arg);
        return;
    }
    out->push_back('\'');
    for (const char c : arg) {
        if (c == '\'') {
            out->append("'\\''");
        } else {
            out->push_back(c);
        }
    }
    out->push_back('\'');
}

// argv as a POSIX shell command line, its words joined by single spaces
inline std::string str_shell_command(std::span<const std::string> argv) {
    std::string out;
    for (const std::string &arg : argv) {
        if (!out.empty()) {
            out.push_back(' ');
        }
        str_append_shell_word(&out, arg);
    }
    return out;
}

// a path setting with a leading "~" expanded and a relative path resolved against the config
// directory, without trailing slashes. index selects a list element. empty when the setting is
// absent or empty
inline std::string str_setting_path(const kbl_host *host, kbl_instance *instance, std::string_view key, u32 index = 0) {
    kbl_str value{};
    if (!host->setting(instance, str_from(key), index, &value) || value.len == 0) {
        return {};
    }
    std::string path = str_expand_path(host, instance, str_view(value));
    if (!path.empty() && path.front() != '/') {
        path = str_path_join(str_view(host->config_dir(instance)), path);
    }
    while (path.size() > 1 && path.back() == '/') {
        path.pop_back();
    }
    return path;
}

// every value of a setting, a scalar counting as a list of one
inline std::vector<std::string> str_setting_list(const kbl_host *host, kbl_instance *instance, std::string_view key) {
    std::vector<std::string> values;
    kbl_str value{};
    while (host->setting(instance, str_from(key), static_cast<u32>(values.size()), &value)) {
        values.emplace_back(str_view(value));
    }
    return values;
}

// false for a value other than "true" or "false". an absent setting keeps out unchanged
inline bool str_setting_bool(const kbl_host *host, kbl_instance *instance, std::string_view key, bool *out) {
    kbl_str value{};
    if (!host->setting(instance, str_from(key), 0, &value)) {
        return true;
    }
    const std::string_view text = str_view(value);
    if (text != "true" && text != "false") {
        return false;
    }
    *out = text == "true";
    return true;
}

constexpr u32 STR_MAX_SETTING_INT = 2147483647;

// false with the reason for a value that is not a decimal integer from min to STR_MAX_SETTING_INT.
// an absent setting keeps out unchanged
inline bool str_setting_int(
    const kbl_host *host, kbl_instance *instance, std::string_view key, u32 min, u32 *out, std::string *error) {
    kbl_str value{};
    if (!host->setting(instance, str_from(key), 0, &value)) {
        return true;
    }
    const std::string_view text = str_view(value);
    bool valid = !text.empty() && text.size() <= 10;
    u64 parsed = 0;
    for (const char c : text) {
        valid = valid && str_ascii_digit(c);
        parsed = parsed * 10 + static_cast<u64>(c - '0');
    }
    if (!valid || parsed < min || parsed > STR_MAX_SETTING_INT) {
        *error = std::string{key} +
                 ": invalid integer (" +
                 std::to_string(min) +
                 "-" +
                 std::to_string(STR_MAX_SETTING_INT) +
                 "): " +
                 std::string{text};
        return false;
    }
    *out = static_cast<u32>(parsed);
    return true;
}

// an image setting: a value containing '/' is a path setting and a file image, any other value an
// icon theme name. default_name when the setting is absent. false with the reason for an empty
// value or an invalid path
inline bool str_setting_image(
    const kbl_host *host, kbl_instance *instance, std::string_view key, std::string_view default_name,
    std::string *image, u32 *kind, std::string *error) {
    kbl_str value{};
    if (!host->setting(instance, str_from(key), 0, &value)) {
        *image = default_name;
        *kind = KBL_IMAGE_ICON;
        return true;
    }
    if (value.len == 0) {
        *error = std::string{key} + ": empty";
        return false;
    }
    if (str_view(value).find('/') == std::string_view::npos) {
        *image = str_view(value);
        *kind = KBL_IMAGE_ICON;
        return true;
    }
    *image = str_setting_path(host, instance, key);
    *kind = KBL_IMAGE_FILE;
    if (image->empty()) {
        *error = std::string{key} + ": invalid path";
        return false;
    }
    return true;
}

enum class str_status {
    ok,
    null_with_length,
    too_long,
    invalid_utf8,
};

// copies a plugin string after checking its pointer and its length against KBL_MAX_STR_LEN, then
// validates UTF-8 on the copy rather than rereading plugin memory. an empty value clears out
str_status str_copy(kbl_str value, std::string *out);

// "<field> is null with length N", "<field> is N bytes long, the limit is M" or "<field> is not
// valid UTF-8"
std::string str_status_message(std::string_view field, kbl_str value, str_status status);
