#include "core/config.h"

#include "core/paths.h"
#include "core/utf8.h"

#include <c4/yml/event_handler_tree.hpp>
#include <c4/yml/parse.hpp>
#include <c4/yml/parse_engine.hpp>
#include <c4/yml/tree.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <csetjmp>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

namespace yml = c4::yml;
using yml::id_type;

constexpr id_type NO_NODE = yml::NONE;

// parser and tree memory. free is a no-op and the whole arena goes at once, which makes a
// longjmp out of the parser leak nothing
struct arena_block final {
    arena_block *next;
    std::size_t capacity;
    std::size_t used;
};

constexpr std::size_t ARENA_ALIGN = alignof(std::max_align_t);
constexpr std::size_t ARENA_HEADER = (sizeof(arena_block) + ARENA_ALIGN - 1) / ARENA_ALIGN * ARENA_ALIGN;
constexpr std::size_t ARENA_BLOCK_SIZE = 64 * 1024;

void *arena_alloc(arena_block **head, std::size_t size) {
    if (size > SIZE_MAX - ARENA_HEADER - ARENA_ALIGN) {
        return nullptr;
    }
    const std::size_t rounded = std::max((size + ARENA_ALIGN - 1) / ARENA_ALIGN * ARENA_ALIGN, ARENA_ALIGN);
    arena_block *block = *head;
    if (block == nullptr || block->capacity - block->used < rounded) {
        const std::size_t capacity = std::max(rounded, ARENA_BLOCK_SIZE);
        void *memory = std::malloc(ARENA_HEADER + capacity);
        if (memory == nullptr) {
            return nullptr;
        }
        block = static_cast<arena_block *>(memory);
        block->next = *head;
        block->capacity = capacity;
        block->used = 0;
        *head = block;
    }
    unsigned char *data = static_cast<unsigned char *>(static_cast<void *>(block)) + ARENA_HEADER;
    void *out = data + block->used;
    block->used += rounded;
    return out;
}

void arena_release(arena_block **head) {
    while (*head != nullptr) {
        arena_block *next = (*head)->next;
        std::free(*head);
        *head = next;
    }
}

constexpr std::size_t GUARD_MESSAGE_SIZE = 512;

// lives across setjmp and longjmp, hence trivially destructible
struct parse_guard final {
    std::jmp_buf jump;
    arena_block *arena;
    bool active;
    u32 line;
    std::size_t message_size;
    char message[GUARD_MESSAGE_SIZE];
};
static_assert(std::is_trivially_destructible_v<parse_guard>);

[[noreturn]] void guard_fail(parse_guard *guard, c4::csubstr message, u32 line) {
    if (!guard->active) {
        // no frame to return to. rapidyaml requires the error callback not to return
        std::abort();
    }
    guard->active = false;
    guard->message_size = std::min(message.len, GUARD_MESSAGE_SIZE);
    if (guard->message_size != 0) {
        std::memcpy(guard->message, message.str, guard->message_size);
    }
    guard->line = line;
    std::longjmp(guard->jump, 1);
}

void *guard_allocate(std::size_t size, void *, void *user_data) {
    parse_guard *guard = static_cast<parse_guard *>(user_data);
    void *memory = arena_alloc(&guard->arena, size);
    if (memory == nullptr) {
        guard_fail(guard, c4::csubstr{"out of memory"}, 0);
    }
    return memory;
}

void guard_free(void *, std::size_t, void *) {}

void guard_error_basic(c4::csubstr message, const yml::ErrorDataBasic &, void *user_data) {
    guard_fail(static_cast<parse_guard *>(user_data), message, 0);
}

void guard_error_parse(c4::csubstr message, const yml::ErrorDataParse &data, void *user_data) {
    const std::size_t line = data.ymlloc.line;
    const u32 clamped = line == yml::npos ? 0 : static_cast<u32>(std::min<std::size_t>(line, UINT32_MAX));
    guard_fail(static_cast<parse_guard *>(user_data), message, clamped);
}

void guard_error_visit(c4::csubstr message, const yml::ErrorDataVisit &, void *user_data) {
    guard_fail(static_cast<parse_guard *>(user_data), message, 0);
}

static_assert(
    alignof(yml::Tree) <= ARENA_ALIGN &&
    alignof(yml::Parser) <= ARENA_ALIGN &&
    alignof(yml::EventHandlerTree) <= ARENA_ALIGN);

// returns the resolved tree, or nullptr with the error in guard. parser, handler and tree live in
// the arena and are never destroyed, since their destructors only free arena memory. only
// trivially destructible locals may exist here, because longjmp skips destructors
yml::Tree *guarded_parse(parse_guard *guard, char *buffer, std::size_t size) {
    if (setjmp(guard->jump) != 0) {
        return nullptr;
    }
    guard->active = true;

    yml::Callbacks callbacks;
    callbacks.set_user_data(guard)
        .set_allocate(guard_allocate)
        .set_free(guard_free)
        .set_error_basic(guard_error_basic)
        .set_error_parse(guard_error_parse)
        .set_error_visit(guard_error_visit);

    yml::Tree *tree = new (guard_allocate(sizeof(yml::Tree), nullptr, guard)) yml::Tree(callbacks);
    yml::EventHandlerTree *handler =
        new (guard_allocate(sizeof(yml::EventHandlerTree), nullptr, guard)) yml::EventHandlerTree(callbacks);
    yml::Parser *parser = new (guard_allocate(sizeof(yml::Parser), nullptr, guard)) yml::Parser(handler);

    yml::parse_in_place(parser, c4::substr{buffer, size}, tree);
    tree->resolve();

    guard->active = false;
    return tree;
}

// everything below runs outside the guarded region and therefore uses only accessors that
// cannot fail on the ids they get
struct converter final {
    const yml::Tree *tree;
    const char *buffer_begin;
    const char *buffer_end;
    std::vector<std::size_t> newlines; // offsets into the unfiltered source
    std::string_view home;
    std::vector<config_diagnostic> *diagnostics;
};

std::string_view view_of(c4::csubstr text) {
    return std::string_view{text.str, text.len};
}

bool in_buffer(const converter &c, const char *ptr) {
    return ptr != nullptr &&
           std::less_equal<const char *>{}(c.buffer_begin, ptr) &&
           std::less<const char *>{}(ptr, c.buffer_end);
}

// in-place filtering keeps every scalar's start offset, so offsets into the filtered buffer
// map onto the original source
u32 node_line(const converter &c, id_type node) {
    const yml::Tree &tree = *c.tree;
    for (id_type up = node; up != NO_NODE; up = tree.parent(up)) {
        for (id_type n = up; n != NO_NODE; n = tree.first_child(n)) {
            const char *ptr = nullptr;
            if (tree.has_key(n) && in_buffer(c, tree.key(n).str)) {
                ptr = tree.key(n).str;
            } else if (tree.has_val(n) && in_buffer(c, tree.val(n).str)) {
                ptr = tree.val(n).str;
            }
            if (ptr != nullptr) {
                const std::size_t offset = static_cast<std::size_t>(ptr - c.buffer_begin);
                const auto before = std::lower_bound(c.newlines.begin(), c.newlines.end(), offset) - c.newlines.begin();
                return static_cast<u32>(std::min<std::size_t>(static_cast<std::size_t>(before), UINT32_MAX - 1) + 1);
            }
        }
    }
    return 0;
}

void report(converter *c, id_type node, std::string_view where, std::string_view what) {
    std::string message = where.empty() ? std::string{what} : fmt::format("{}: {}", where, what);
    c->diagnostics->push_back(config_diagnostic{node_line(*c, node), std::move(message)});
}

void report_expected(converter *c, id_type node, std::string_view where, std::string_view expected) {
    report(c, node, where, fmt::format("expected {}", expected));
}

std::string field(std::string_view where, std::string_view key) {
    return where.empty() ? std::string{key} : fmt::format("{}.{}", where, key);
}

bool is_null(const yml::Tree &tree, id_type node) {
    return tree.has_val(node) && tree.val_is_null(node);
}

id_type find(const converter &c, id_type map, std::string_view key) {
    return c.tree->find_child(map, c4::csubstr{key.data(), key.size()});
}

bool check_text(converter *c, id_type node, std::string_view where, std::string_view text) {
    if (!utf8_valid(text)) {
        report(c, node, where, "invalid UTF-8");
        return false;
    }
    if (text.find('\0') != std::string_view::npos) {
        report(c, node, where, "contains a NUL byte");
        return false;
    }
    return true;
}

// a non-null scalar
bool read_scalar(converter *c, id_type node, std::string_view where, std::string_view expected, std::string *out) {
    const yml::Tree &tree = *c->tree;
    if (!tree.has_val(node) || tree.val_is_null(node)) {
        report_expected(c, node, where, expected);
        return false;
    }
    const std::string_view text = view_of(tree.val(node));
    if (!check_text(c, node, where, text)) {
        return false;
    }
    out->assign(text);
    return true;
}

bool read_text(converter *c, id_type node, std::string_view where, std::string *out) {
    std::string text;
    if (!read_scalar(c, node, where, "a string", &text)) {
        return false;
    }
    if (text.empty()) {
        report(c, node, where, "must not be empty");
        return false;
    }
    *out = std::move(text);
    return true;
}

// false when key is absent
bool read_text_key(converter *c, id_type map, std::string_view where, std::string_view key, std::string *out) {
    const id_type node = find(*c, map, key);
    if (node == NO_NODE) {
        return false;
    }
    read_text(c, node, field(where, key), out);
    return true;
}

void report_missing(converter *c, id_type map, std::string_view where, std::string_view key) {
    report(c, map, where, fmt::format("missing key '{}'", key));
}

constexpr u32 INT_MAX_VALUE = 2147483647;
constexpr std::string_view INT_EXPECTED = "an integer from 1 to 2147483647";
constexpr std::string_view FRACTION_EXPECTED = "a number from 0 to 1";
constexpr std::string_view BOOL_EXPECTED = "true or false";

bool parse_positive_int(std::string_view text, u32 *out) {
    if (text.empty()) {
        return false;
    }
    u64 value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        value = value * 10 + static_cast<u64>(ch - '0');
        if (value > INT_MAX_VALUE) {
            return false;
        }
    }
    if (value == 0) {
        return false;
    }
    *out = static_cast<u32>(value);
    return true;
}

// digits with an optional fraction: "1", "0.25", ".5", "1.", without sign or exponent
bool parse_decimal(std::string_view text, f64 *out) {
    constexpr u64 SATURATED = 10;
    constexpr int MAX_FRACTION_DIGITS = 17;
    u64 whole = 0;
    u64 fraction = 0;
    f64 scale = 1.0;
    int fraction_digits = 0;
    bool any_digit = false;
    bool dot = false;
    for (const char ch : text) {
        if (ch == '.') {
            if (dot) {
                return false;
            }
            dot = true;
            continue;
        }
        if (ch < '0' || ch > '9') {
            return false;
        }
        any_digit = true;
        const u64 digit = static_cast<u64>(ch - '0');
        if (!dot) {
            // the range check only needs to know that the value exceeds 1
            whole = std::min(whole * 10 + digit, SATURATED);
        } else if (fraction_digits < MAX_FRACTION_DIGITS) {
            fraction = fraction * 10 + digit;
            scale *= 10.0;
            ++fraction_digits;
        }
    }
    if (!any_digit) {
        return false;
    }
    *out = static_cast<f64>(whole) + static_cast<f64>(fraction) / scale;
    return true;
}

void read_int_key(converter *c, id_type map, std::string_view where, std::string_view key, u32 *out) {
    const id_type node = find(*c, map, key);
    if (node == NO_NODE) {
        return;
    }
    const std::string path = field(where, key);
    std::string text;
    if (!read_scalar(c, node, path, INT_EXPECTED, &text)) {
        return;
    }
    if (!parse_positive_int(text, out)) {
        report_expected(c, node, path, INT_EXPECTED);
    }
}

void read_fraction_key(converter *c, id_type map, std::string_view where, std::string_view key, f64 *out) {
    const id_type node = find(*c, map, key);
    if (node == NO_NODE) {
        return;
    }
    const std::string path = field(where, key);
    std::string text;
    if (!read_scalar(c, node, path, FRACTION_EXPECTED, &text)) {
        return;
    }
    f64 value = 0.0;
    if (!parse_decimal(text, &value) || value > 1.0) {
        report_expected(c, node, path, FRACTION_EXPECTED);
        return;
    }
    *out = value;
}

void read_bool_key(converter *c, id_type map, std::string_view where, std::string_view key, bool *out) {
    const id_type node = find(*c, map, key);
    if (node == NO_NODE) {
        return;
    }
    const std::string path = field(where, key);
    std::string text;
    if (!read_scalar(c, node, path, BOOL_EXPECTED, &text)) {
        return;
    }
    if (text == "true") {
        *out = true;
    } else if (text == "false") {
        *out = false;
    } else {
        report_expected(c, node, path, BOOL_EXPECTED);
    }
}

constexpr std::size_t NO_CHOICE = SIZE_MAX;

// false when key is absent. *index stays NO_CHOICE for a value outside names
bool read_choice_key(
    converter *c, id_type map, std::string_view where, std::string_view key, std::span<const std::string_view> names,
    std::size_t *index) {
    *index = NO_CHOICE;
    const id_type node = find(*c, map, key);
    if (node == NO_NODE) {
        return false;
    }
    std::string expected = "one of";
    for (std::size_t i = 0; i < names.size(); ++i) {
        expected += i == 0 ? " " : ", ";
        expected += names[i];
    }
    const std::string path = field(where, key);
    std::string text;
    if (!read_scalar(c, node, path, expected, &text)) {
        return true;
    }
    const auto it = std::find(names.begin(), names.end(), text);
    if (it == names.end()) {
        report_expected(c, node, path, expected);
        return true;
    }
    *index = static_cast<std::size_t>(it - names.begin());
    return true;
}

// reports duplicate keys, and keys outside known unless known is empty
void check_keys(converter *c, id_type map, std::string_view where, std::span<const std::string_view> known) {
    const yml::Tree &tree = *c->tree;
    for (id_type child = tree.first_child(map); child != NO_NODE; child = tree.next_sibling(child)) {
        const std::string_view key = view_of(tree.key(child));
        if (!known.empty() && std::find(known.begin(), known.end(), key) == known.end()) {
            report(c, child, where, fmt::format("unknown key '{}'", key));
        }
        for (id_type prev = tree.first_child(map); prev != child; prev = tree.next_sibling(prev)) {
            if (view_of(tree.key(prev)) == key) {
                report(c, child, where, fmt::format("duplicate key '{}'", key));
                break;
            }
        }
    }
}

enum container_kind {
    CONTAINER_MAP,
    CONTAINER_SEQ,
};

// false after reporting a value of another kind. *out is NO_NODE when the key is absent or null
bool find_container(
    converter *c, id_type map, std::string_view where, std::string_view key, container_kind kind, id_type *out) {
    *out = NO_NODE;
    const yml::Tree &tree = *c->tree;
    const id_type node = find(*c, map, key);
    if (node == NO_NODE || is_null(tree, node)) {
        return true;
    }
    const bool matches = kind == CONTAINER_MAP ? tree.is_map(node) : tree.is_seq(node);
    if (!matches) {
        report_expected(c, node, field(where, key), kind == CONTAINER_MAP ? "a mapping" : "a list");
        return false;
    }
    *out = node;
    return true;
}

// a checked mapping section, or NO_NODE
id_type open_section(converter *c, id_type map, std::string_view key, std::span<const std::string_view> known) {
    id_type node = NO_NODE;
    find_container(c, map, "", key, CONTAINER_MAP, &node);
    if (node != NO_NODE) {
        check_keys(c, node, key, known);
    }
    return node;
}

constexpr std::string_view ROOT_KEYS[] = {"window", "mouse", "limits", "clipboard", "plugin_paths", "instances"};
constexpr std::string_view WINDOW_KEYS[] = {"width", "max_height", "top"};
constexpr std::string_view MOUSE_KEYS[] = {"middle_click_paste"};
constexpr std::string_view LIMITS_KEYS[] = {"items_per_section"};
constexpr std::string_view CLIPBOARD_KEYS[] = {"sensitive_clear_seconds"};
constexpr std::string_view INSTANCE_KEYS[] = {
    "name", "title", "plugin", "max_items", "private_dir", "triggers", "settings"};
constexpr std::string_view TRIGGER_KEYS[] = {"match", "pattern"};

// in enum order of trigger_match and private_dir_kind
constexpr std::string_view MATCH_NAMES[] = {"any", "prefix", "regex"};
constexpr std::string_view PRIVATE_DIR_NAMES[] = {"temporary", "persistent"};

void convert_plugin_paths(converter *c, id_type root, config *out) {
    const yml::Tree &tree = *c->tree;
    id_type list = NO_NODE;
    find_container(c, root, "", "plugin_paths", CONTAINER_SEQ, &list);
    if (list == NO_NODE) {
        return;
    }
    std::size_t index = 0;
    for (id_type entry = tree.first_child(list); entry != NO_NODE; entry = tree.next_sibling(entry), ++index) {
        const std::string where = fmt::format("plugin_paths[{}]", index);
        std::string text;
        if (!read_text(c, entry, where, &text)) {
            continue;
        }
        std::string path = paths_expand_home(text, c->home);
        if (path.front() != '/') {
            report(c, entry, where, "must be an absolute path");
            continue;
        }
        out->plugin_paths.push_back(std::move(path));
    }
}

void convert_trigger(converter *c, id_type node, std::string_view where, config_instance *instance) {
    config_trigger trigger;
    trigger.line = node_line(*c, node);
    if (!c->tree->is_map(node)) {
        report_expected(c, node, where, "a mapping");
        return;
    }
    check_keys(c, node, where, TRIGGER_KEYS);

    std::size_t match = NO_CHOICE;
    if (!read_choice_key(c, node, where, "match", MATCH_NAMES, &match)) {
        report_missing(c, node, where, "match");
    }
    const id_type pattern = find(*c, node, "pattern");
    if (match != NO_CHOICE) {
        trigger.match = static_cast<trigger_match>(match);
        if (trigger.match == trigger_match::any) {
            if (pattern != NO_NODE) {
                report(c, pattern, field(where, "pattern"), "not allowed for match 'any'");
            }
        } else if (pattern == NO_NODE) {
            report_missing(c, node, where, "pattern");
        } else {
            trigger.pattern_line = node_line(*c, pattern);
            read_text(c, pattern, field(where, "pattern"), &trigger.pattern);
        }
    }
    instance->triggers.push_back(std::move(trigger));
}

void convert_settings(converter *c, id_type map, std::string_view where, config_instance *instance) {
    const yml::Tree &tree = *c->tree;
    check_keys(c, map, where, {});
    for (id_type entry = tree.first_child(map); entry != NO_NODE; entry = tree.next_sibling(entry)) {
        config_setting setting;
        const std::string_view key = view_of(tree.key(entry));
        const std::string path = field(where, key);
        if (!check_text(c, entry, path, key)) {
            continue;
        }
        setting.key.assign(key);

        if (tree.is_seq(entry)) {
            std::size_t index = 0;
            for (id_type value = tree.first_child(entry); value != NO_NODE; value = tree.next_sibling(value), ++index) {
                std::string text;
                if (read_scalar(c, value, fmt::format("{}[{}]", path, index), "a string", &text)) {
                    setting.values.push_back(std::move(text));
                }
            }
        } else if (tree.is_map(entry)) {
            report(c, entry, path, "nested mappings are not allowed");
            continue;
        } else if (!is_null(tree, entry)) {
            std::string text;
            if (read_scalar(c, entry, path, "a string or a list of strings", &text)) {
                setting.values.push_back(std::move(text));
            }
        }
        instance->settings.push_back(std::move(setting));
    }
}

void convert_instance(converter *c, id_type node, std::string_view where, config *out) {
    const yml::Tree &tree = *c->tree;
    if (!tree.is_map(node)) {
        report_expected(c, node, where, "a mapping");
        return;
    }
    check_keys(c, node, where, INSTANCE_KEYS);

    // kept even when incomplete, which lets validation check the rest
    config_instance instance;
    instance.line = node_line(*c, node);
    if (!read_text_key(c, node, where, "name", &instance.name)) {
        report_missing(c, node, where, "name");
    }
    if (!read_text_key(c, node, where, "title", &instance.title)) {
        instance.title = instance.name;
    }
    if (!read_text_key(c, node, where, "plugin", &instance.plugin)) {
        report_missing(c, node, where, "plugin");
    }
    read_int_key(c, node, where, "max_items", &instance.max_items);

    std::size_t private_dir = NO_CHOICE;
    read_choice_key(c, node, where, "private_dir", PRIVATE_DIR_NAMES, &private_dir);
    if (private_dir != NO_CHOICE) {
        instance.private_dir = static_cast<private_dir_kind>(private_dir);
    }

    const std::string triggers_where = field(where, "triggers");
    id_type triggers = NO_NODE;
    if (find_container(c, node, where, "triggers", CONTAINER_SEQ, &triggers)) {
        if (triggers == NO_NODE || tree.num_children(triggers) == 0) {
            report(c, triggers != NO_NODE ? triggers : node, triggers_where, "needs at least one entry");
        } else {
            std::size_t index = 0;
            for (id_type t = tree.first_child(triggers); t != NO_NODE; t = tree.next_sibling(t), ++index) {
                convert_trigger(c, t, fmt::format("{}[{}]", triggers_where, index), &instance);
            }
        }
    }

    id_type settings = NO_NODE;
    find_container(c, node, where, "settings", CONTAINER_MAP, &settings);
    if (settings != NO_NODE) {
        convert_settings(c, settings, field(where, "settings"), &instance);
    }

    out->instances.push_back(std::move(instance));
}

void convert_root(converter *c, id_type root, config *out) {
    const yml::Tree &tree = *c->tree;
    check_keys(c, root, "", ROOT_KEYS);

    const id_type window = open_section(c, root, "window", WINDOW_KEYS);
    if (window != NO_NODE) {
        read_int_key(c, window, "window", "width", &out->window_width);
        read_int_key(c, window, "window", "max_height", &out->window_max_height);
        read_fraction_key(c, window, "window", "top", &out->window_top);
    }
    const id_type mouse = open_section(c, root, "mouse", MOUSE_KEYS);
    if (mouse != NO_NODE) {
        read_bool_key(c, mouse, "mouse", "middle_click_paste", &out->middle_click_paste);
    }
    const id_type limits = open_section(c, root, "limits", LIMITS_KEYS);
    if (limits != NO_NODE) {
        read_int_key(c, limits, "limits", "items_per_section", &out->items_per_section);
    }
    const id_type clipboard = open_section(c, root, "clipboard", CLIPBOARD_KEYS);
    if (clipboard != NO_NODE) {
        read_int_key(c, clipboard, "clipboard", "sensitive_clear_seconds", &out->sensitive_clear_seconds);
    }

    convert_plugin_paths(c, root, out);

    id_type instances = NO_NODE;
    find_container(c, root, "", "instances", CONTAINER_SEQ, &instances);
    if (instances != NO_NODE) {
        std::size_t index = 0;
        for (id_type node = tree.first_child(instances); node != NO_NODE; node = tree.next_sibling(node), ++index) {
            convert_instance(c, node, fmt::format("instances[{}]", index), out);
        }
    }
}

void convert(converter *c, config *out) {
    const yml::Tree &tree = *c->tree;
    id_type root = tree.root_id_maybe();
    if (root == NO_NODE) {
        return;
    }
    if (tree.is_stream(root)) {
        const id_type documents = tree.num_children(root);
        if (documents == 0) {
            return;
        }
        if (documents > 1) {
            report(c, tree.child(root, 1), "", "expected a single YAML document");
            return;
        }
        root = tree.first_child(root);
    }
    if (tree.is_map(root)) {
        convert_root(c, root, out);
        return;
    }
    // an empty or comment-only document leaves the defaults
    if (tree.is_seq(root) || (tree.has_val(root) && !tree.val_is_null(root))) {
        report(c, root, "", "expected a mapping at the top level");
    }
}

} // namespace

bool config_parse(
    std::string_view source, std::string_view home, config *out, std::vector<config_diagnostic> *diagnostics) {
    const std::size_t before = diagnostics->size();

    // parse_in_place filters scalars inside this copy
    std::string buffer{source};
    parse_guard guard{};
    const yml::Tree *tree = guarded_parse(&guard, buffer.data(), buffer.size());
    if (tree == nullptr) {
        diagnostics->push_back(
            config_diagnostic{
                guard.line, fmt::format("invalid YAML: {}", std::string_view{guard.message, guard.message_size})});
    } else {
        converter c{tree, buffer.data(), buffer.data() + buffer.size(), {}, home, diagnostics};
        for (std::size_t i = 0; i < source.size(); ++i) {
            if (source[i] == '\n') {
                c.newlines.push_back(i);
            }
        }
        convert(&c, out);
    }
    arena_release(&guard.arena);
    return diagnostics->size() == before;
}
