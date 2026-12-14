#include "plugins/desktop-entries/desktop_exec.h"

#include "core/types.h"

#include <cstddef>
#include <utility>

namespace {

constexpr std::string_view DOUBLE_QUOTE_ESCAPES = "\"`$\\";

constexpr bool separator(char c) {
    return c == ' ' || c == '\t' || c == '\n';
}

// splits a command line into unquoted arguments
bool tokenize(std::string_view line, std::vector<std::string> *out) {
    std::size_t i = 0;
    const std::size_t n = line.size();

    while (true) {
        while (i < n && separator(line[i])) {
            ++i;
        }
        if (i >= n) {
            return true;
        }

        std::string arg;
        while (i < n && !separator(line[i])) {
            const char c = line[i];
            if (c == '"') {
                ++i;
                while (true) {
                    if (i >= n) {
                        return false;
                    }
                    if (line[i] == '"') {
                        ++i;
                        break;
                    }
                    if (line[i] == '\\' &&
                        i + 1 < n &&
                        DOUBLE_QUOTE_ESCAPES.find(line[i + 1]) != std::string_view::npos) {
                        arg.push_back(line[i + 1]);
                        i += 2;
                    } else {
                        arg.push_back(line[i]);
                        ++i;
                    }
                }
            } else if (c == '\'') {
                const std::size_t close = line.find('\'', i + 1);
                if (close == std::string_view::npos) {
                    return false;
                }
                arg.append(line.substr(i + 1, close - i - 1));
                i = close + 1;
            } else if (c == '\\') {
                if (i + 1 >= n) {
                    return false;
                }
                arg.push_back(line[i + 1]);
                i += 2;
            } else {
                arg.push_back(c);
                ++i;
            }
        }
        out->push_back(std::move(arg));
    }
}

// expands the field codes of one unquoted argument into out, counting file codes
bool expand(std::string_view arg, const desktop_exec_fields &fields, u32 *file_codes, std::vector<std::string> *out) {
    if (arg == "%i") {
        if (!fields.icon.empty()) {
            out->emplace_back("--icon");
            out->emplace_back(fields.icon);
        }
        return true;
    }

    std::string result;
    bool removed = false;
    bool kept = false; // anything other than a removed code

    for (std::size_t i = 0; i < arg.size(); ++i) {
        if (arg[i] != '%') {
            result.push_back(arg[i]);
            kept = true;
            continue;
        }

        if (++i >= arg.size()) {
            return false;
        }

        switch (arg[i]) {
            case '%':
                result.push_back('%');
                kept = true;
                break;
            case 'f':
            case 'F':
            case 'u':
            case 'U':
                ++*file_codes;
                removed = true;
                break;
            case 'd':
            case 'D':
            case 'n':
            case 'N':
            case 'v':
            case 'm':
                removed = true;
                break;
            case 'c':
                result.append(fields.title);
                kept = true;
                break;
            case 'k':
                result.append(fields.path);
                kept = true;
                break;
            default: // %i inside a word and unknown codes
                return false;
        }
    }

    if (removed && !kept) {
        return true;
    }

    out->push_back(std::move(result));
    return true;
}

} // namespace

std::string desktop_unescape(std::string_view value) {
    std::string out;
    out.reserve(value.size());

    for (std::size_t i = 0; i < value.size(); ++i) {
        const char c = value[i];
        if (c != '\\' || i + 1 >= value.size()) {
            out.push_back(c);
            continue;
        }
        switch (value[i + 1]) {
            case 's':
                out.push_back(' ');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case '\\':
                out.push_back('\\');
                break;
            default:
                out.push_back(c);
                continue; // the next character is read on its own
        }
        ++i;
    }

    return out;
}

bool desktop_exec_argv(std::string_view value, const desktop_exec_fields &fields, std::vector<std::string> *out) {
    out->clear();
    std::vector<std::string> args;
    if (!tokenize(desktop_unescape(value), &args)) {
        return false;
    }

    u32 file_codes = 0;
    for (const std::string &arg : args) {
        if (!expand(arg, fields, &file_codes, out)) {
            return false;
        }
    }

    return file_codes <= 1 && !out->empty() && !out->front().empty();
}
