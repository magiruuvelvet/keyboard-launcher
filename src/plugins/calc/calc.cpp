#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "plugins/calc/calc_parse.h"
#include "plugins/calc/calc_units.h"
#include "plugins/calc/calc_value.h"

#include <mpfr.h>

#include <cstddef>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view APPROX_MARK = "\xE2\x89\x88 "; // U+2248 ALMOST EQUAL TO and a space

struct calc_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::optional<std::string> help_prefix;
};

struct copy_action final {
    std::string label;
    std::string payload;
};

void report_error(const calc_state &s, u64 generation, calc_error error, std::string_view function) {
    switch (error) {
        case calc_error::division_by_zero:
            str_diagnostic(s.host, s.instance, generation, "Division by zero");
            break;
        case calc_error::zero_negative_power:
            str_diagnostic(s.host, s.instance, generation, "Zero raised to a negative power");
            break;
        case calc_error::negative_base:
            str_diagnostic(
                s.host, s.instance, generation, "A negative number raised to a non-integer power has no real result");
            break;
        case calc_error::domain:
            if (function.empty()) {
                str_diagnostic(s.host, s.instance, generation, "The result is not a real number");
            } else {
                const kbl_arg args[] = {{str_from("function"), str_from(function)}};
                str_diagnostic(s.host, s.instance, generation, "{function} has no real result for this argument", args);
            }
            break;
        case calc_error::overflow:
            str_diagnostic(s.host, s.instance, generation, "The result is too large");
            break;
        case calc_error::none:
        default:
            break;
    }
}

std::vector<std::string_view> split_words(std::string_view text) {
    std::vector<std::string_view> words;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && str_ascii_space(text[i])) {
            ++i;
        }
        const std::size_t start = i;
        while (i < text.size() && !str_ascii_space(text[i])) {
            ++i;
        }
        if (i > start) {
            words.push_back(text.substr(start, i - start));
        }
    }
    return words;
}

std::string join_words(std::span<const std::string_view> words) {
    std::string out;
    for (const std::string_view word : words) {
        if (!out.empty()) {
            out += ' ';
        }
        out += word;
    }
    return out;
}

// a fraction or a negative value in parentheses, which keeps an appended operator from binding
// to a part of it
std::string completion_form(const std::string &text) {
    if (!text.empty() && (text[0] == '-' || text.find('/') != std::string::npos)) {
        return "(" + text + ")";
    }
    return text;
}

void push_item(
    const calc_state &s, u64 generation, std::string_view key, std::string_view title, std::string_view subtitle,
    std::string_view completion, std::span<const copy_action> copies) {
    kbl_str payloads[2] = {};
    kbl_action actions[2] = {};
    const std::size_t count = copies.size() < 2 ? copies.size() : 2;
    for (std::size_t i = 0; i < count; ++i) {
        payloads[i] = str_from(copies[i].payload);
        actions[i].label = str_from(copies[i].label);
        actions[i].kind = KBL_ACTION_COPY;
        actions[i].args = &payloads[i];
        actions[i].arg_count = 1;
    }
    kbl_item item{};
    item.key = str_from(key);
    item.title = str_from(title);
    item.subtitle = str_from(subtitle);
    item.completion = str_from(completion);
    item.actions = actions;
    item.action_count = static_cast<u32>(count);
    s.host->push_items(s.instance, generation, &item, 1);
}

void push_result(const calc_state &s, u64 generation, calc_value *v, std::string_view query) {
    calc_settle(v);
    std::string title;
    std::string subtitle{str_trim(query)};
    std::string approximation; // set where the subtitle shows it
    if (v->exact) {
        title = calc_exact_text(*v);
        if (!calc_terminates(*v)) {
            approximation = calc_rounded_text(*v);
            subtitle = std::string{APPROX_MARK} + approximation;
        }
    } else {
        title = calc_rounded_text(*v);
    }
    // a lone number that reads back unchanged tells nothing and would crowd out other plugins
    if (approximation.empty() && title == subtitle) {
        return;
    }
    const copy_action copies[] = {{str_translate(s.host, s.instance, "Copy"), title},
        {str_translate(s.host, s.instance, "Copy approximation"), approximation}};
    const std::size_t count = approximation.empty() ? 1 : 2;
    push_item(s, generation, "result", title, subtitle, completion_form(title), std::span{copies, count});
}

// false after a reported error
bool push_conversion(
    const calc_state &s, u64 generation, const calc_value &v, const calc_unit &from, const calc_unit &to) {
    calc_value converted;
    const calc_error error = calc_convert(v, from, to, &converted);
    if (error != calc_error::none) {
        report_error(s, generation, error, {});
        return false;
    }
    calc_settle(&converted);
    const bool rounded = !calc_terminates(converted);
    const std::string value = rounded ? calc_rounded_text(converted) : calc_exact_text(converted);
    // an exact value completes exactly, as a fraction where it doesn't terminate
    const std::string exact = converted.exact ? calc_exact_text(converted) : value;

    const std::string symbol{to.symbol};
    const std::string title = value + " " + symbol;
    std::string subtitle = rounded ? std::string{APPROX_MARK} : std::string{};
    subtitle += str_translate(s.host, s.instance, to.name);
    const copy_action copies[] = {{str_translate(s.host, s.instance, "Copy"), value},
        {str_translate(s.host, s.instance, "Copy with unit"), title}};
    push_item(s, generation, symbol, title, subtitle, completion_form(exact) + " " + symbol, copies);
    return true;
}

void push_base(const calc_state &s, u64 generation, calc_value *v, const calc_base &base) {
    calc_settle(v);
    if (!calc_is_integer(*v)) {
        const kbl_arg args[] = {{str_from("base"), str_from(base.symbol)}};
        str_diagnostic(s.host, s.instance, generation, "Only an exact integer converts to {base}", args);
        return;
    }
    const std::string title = calc_base_text(*v, base.radix);
    const std::string subtitle = str_translate(s.host, s.instance, base.name);
    const copy_action copies[] = {{str_translate(s.host, s.instance, "Copy"), title}};
    push_item(s, generation, base.symbol, title, subtitle, completion_form(title), copies);
}

void report_mismatch(const calc_state &s, u64 generation, std::string_view source, std::string_view target) {
    const kbl_arg args[] = {{str_from("source"), str_from(source)}, {str_from("target"), str_from(target)}};
    str_diagnostic(s.host, s.instance, generation, "{source} doesn't convert to {target}", args);
}

void run_units(const calc_state &s, u64 generation, calc_value *v, const calc_parse_result &parsed) {
    const std::vector<std::string_view> words = split_words(parsed.unit_part);
    std::size_t to_index = words.size();
    for (std::size_t i = 0; i < words.size(); ++i) {
        if (words[i] == "to") {
            to_index = i;
            break;
        }
    }
    const std::span<const std::string_view> all{words};
    const std::string source = join_words(all.first(to_index));
    std::string target;
    if (to_index < words.size()) {
        target = join_words(all.subspan(to_index + 1));
        if (target.empty()) {
            return; // the target is still being typed
        }
    }

    // unknown names may be units still being typed
    const calc_unit *from = source.empty() ? nullptr : calc_find_unit(source);
    if (!source.empty() && from == nullptr) {
        return;
    }
    const calc_unit *to = target.empty() ? nullptr : calc_find_unit(target);
    const calc_base *base = target.empty() ? nullptr : calc_find_base(target);
    if (!target.empty() && to == nullptr && base == nullptr) {
        return;
    }

    if (parsed.error != calc_error::none) {
        report_error(s, generation, parsed.error, parsed.function);
        return;
    }
    if (from == nullptr) {
        if (base != nullptr) {
            push_base(s, generation, v, *base);
            return;
        }
        const kbl_arg args[] = {{str_from("target"), str_from(target)}};
        str_diagnostic(s.host, s.instance, generation, "Converting to {target} needs a unit after the number", args);
        return;
    }
    if (!target.empty()) {
        if (to == nullptr || to->kind != from->kind) {
            report_mismatch(s, generation, source, target);
            return;
        }
        push_conversion(s, generation, *v, *from, *to);
        return;
    }

    u32 remaining = s.host->item_cap(s.instance);
    for (const calc_unit &unit : calc_units()) {
        if (remaining == 0) {
            break;
        }
        if (unit.kind != from->kind || &unit == from) {
            continue;
        }
        if (!push_conversion(s, generation, *v, *from, unit)) {
            break;
        }
        --remaining;
    }
}

void push_help(const calc_state &s, u64 generation, std::string_view filter) {
    u32 remaining = s.host->item_cap(s.instance);
    for (const calc_name &entry : calc_names()) {
        if (remaining == 0) {
            break;
        }
        const std::string description = str_translate(s.host, s.instance, entry.description);
        const kbl_str fields[] = {str_from(entry.name), str_from(description)};
        if (!s.host->filter_match(str_from(filter), fields, 2)) {
            continue;
        }
        const bool function = entry.constant == nullptr;
        const std::string title = function ? std::string{entry.name} + "(x)" : std::string{entry.name};
        const std::string completion = function ? std::string{entry.name} + "(" : std::string{entry.name};
        push_item(s, generation, entry.name, title, description, completion, {});
        --remaining;
    }
}

void run_query(const calc_state &s, u64 generation, std::string_view query) {
    if (s.help_prefix && query.starts_with(*s.help_prefix)) {
        push_help(s, generation, query.substr(s.help_prefix->size()));
        return;
    }
    calc_value v;
    calc_parse_result parsed;
    calc_parse(query, &v, &parsed);
    if (!parsed.complete) {
        return;
    }
    if (!parsed.unit_part.empty()) {
        run_units(s, generation, &v, parsed);
        return;
    }
    if (parsed.error != calc_error::none) {
        report_error(s, generation, parsed.error, parsed.function);
        return;
    }
    push_result(s, generation, &v, query);
}

bool calc_create(const kbl_host *host, kbl_instance *instance, void **state) {
    std::optional<std::string> help_prefix;
    kbl_str value{};
    if (host->setting(instance, str_from("help_prefix"), 0, &value)) {
        // an empty prefix would turn every query into a help query
        if (value.len == 0) {
            host->log(instance, str_from("help_prefix is empty"));
            return false;
        }
        help_prefix.emplace(str_view(value));
    }
    *state = new (std::nothrow) calc_state{host, instance, std::move(help_prefix)};
    if (*state == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    return true;
}

void calc_destroy(void *state) {
    delete static_cast<calc_state *>(state);
}

void calc_query(void *state, u64 generation, const kbl_match *match) {
    run_query(*static_cast<const calc_state *>(state), generation, str_view(match->query));
    // MPFR caches constants such as pi per thread, and destroy may run elsewhere
    mpfr_free_cache2(MPFR_FREE_LOCAL_CACHE);
}

u32 calc_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin CALC_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("calc");
    plugin.name = str_from("Calculator");
    plugin.description = str_from("Evaluate arithmetic and convert units");
    plugin.create = calc_create;
    plugin.destroy = calc_destroy;
    plugin.query = calc_query;
    plugin.invoke = calc_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &CALC_PLUGIN;
}
