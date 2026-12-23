#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"

#include <unicode/uchar.h>
#include <unicode/umachine.h>
#include <unicode/utf8.h>
#include <unicode/utypes.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr u32 MAX_CODE_POINT = 0x10ffff;
constexpr std::size_t MAX_DIGITS = 6;
constexpr UChar32 DOTTED_CIRCLE = 0x25cc;

struct control_alias final {
    UChar32 code_point;
    std::string_view alias;
};

// the first alias of type control per code point in NameAliases.txt, which ICU4C doesn't contain by default
// https://www.unicode.org/Public/UCD/latest/ucd/NameAliases.txt
constexpr control_alias CONTROL_ALIASES[] = {
    {0x0000, "NULL"},
    {0x0001, "START OF HEADING"},
    {0x0002, "START OF TEXT"},
    {0x0003, "END OF TEXT"},
    {0x0004, "END OF TRANSMISSION"},
    {0x0005, "ENQUIRY"},
    {0x0006, "ACKNOWLEDGE"},
    {0x0007, "ALERT"},
    {0x0008, "BACKSPACE"},
    {0x0009, "CHARACTER TABULATION"},
    {0x000a, "LINE FEED"},
    {0x000b, "LINE TABULATION"},
    {0x000c, "FORM FEED"},
    {0x000d, "CARRIAGE RETURN"},
    {0x000e, "SHIFT OUT"},
    {0x000f, "SHIFT IN"},
    {0x0010, "DATA LINK ESCAPE"},
    {0x0011, "DEVICE CONTROL ONE"},
    {0x0012, "DEVICE CONTROL TWO"},
    {0x0013, "DEVICE CONTROL THREE"},
    {0x0014, "DEVICE CONTROL FOUR"},
    {0x0015, "NEGATIVE ACKNOWLEDGE"},
    {0x0016, "SYNCHRONOUS IDLE"},
    {0x0017, "END OF TRANSMISSION BLOCK"},
    {0x0018, "CANCEL"},
    {0x0019, "END OF MEDIUM"},
    {0x001a, "SUBSTITUTE"},
    {0x001b, "ESCAPE"},
    {0x001c, "INFORMATION SEPARATOR FOUR"},
    {0x001d, "INFORMATION SEPARATOR THREE"},
    {0x001e, "INFORMATION SEPARATOR TWO"},
    {0x001f, "INFORMATION SEPARATOR ONE"},
    {0x007f, "DELETE"},
    {0x0082, "BREAK PERMITTED HERE"},
    {0x0083, "NO BREAK HERE"},
    {0x0084, "INDEX"},
    {0x0085, "NEXT LINE"},
    {0x0086, "START OF SELECTED AREA"},
    {0x0087, "END OF SELECTED AREA"},
    {0x0088, "CHARACTER TABULATION SET"},
    {0x0089, "CHARACTER TABULATION WITH JUSTIFICATION"},
    {0x008a, "LINE TABULATION SET"},
    {0x008b, "PARTIAL LINE FORWARD"},
    {0x008c, "PARTIAL LINE BACKWARD"},
    {0x008d, "REVERSE LINE FEED"},
    {0x008e, "SINGLE SHIFT TWO"},
    {0x008f, "SINGLE SHIFT THREE"},
    {0x0090, "DEVICE CONTROL STRING"},
    {0x0091, "PRIVATE USE ONE"},
    {0x0092, "PRIVATE USE TWO"},
    {0x0093, "SET TRANSMIT STATE"},
    {0x0094, "CANCEL CHARACTER"},
    {0x0095, "MESSAGE WAITING"},
    {0x0096, "START OF GUARDED AREA"},
    {0x0097, "END OF GUARDED AREA"},
    {0x0098, "START OF STRING"},
    {0x009a, "SINGLE CHARACTER INTRODUCER"},
    {0x009b, "CONTROL SEQUENCE INTRODUCER"},
    {0x009c, "STRING TERMINATOR"},
    {0x009d, "OPERATING SYSTEM COMMAND"},
    {0x009e, "PRIVACY MESSAGE"},
    {0x009f, "APPLICATION PROGRAM COMMAND"},
};

enum class unicode_mode {
    notation,
    name,
    character,
};

struct unicode_state final {
    const kbl_host *host;
    kbl_instance *instance;
    unicode_mode mode;
};

enum class parse_status {
    ok,
    empty,
    not_hex,
    too_long,
    too_large,
};

s32 hex_digit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

parse_status parse_code_point(std::string_view digits, u32 *out) {
    if (digits.empty()) {
        return parse_status::empty;
    }
    u32 value = 0;
    for (const char c : digits) {
        const s32 digit = hex_digit(c);
        if (digit < 0) {
            return parse_status::not_hex;
        }
        value = (value << 4) | static_cast<u32>(digit);
    }
    // the value only means something once every character is known to be a digit
    if (digits.size() > MAX_DIGITS) {
        return parse_status::too_long;
    }
    if (value > MAX_CODE_POINT) {
        return parse_status::too_large;
    }
    *out = value;
    return parse_status::ok;
}

// uppercase, padded with zeros to four digits
std::string hex4(UChar32 c) {
    constexpr std::string_view DIGITS = "0123456789ABCDEF";
    std::string out;
    u32 value = static_cast<u32>(c);
    do {
        out.insert(out.begin(), DIGITS[value & 0xf]);
        value >>= 4;
    } while (value != 0);
    if (out.size() < 4) {
        out.insert(0, 4 - out.size(), '0');
    }
    return out;
}

// the Unicode Standard's code point label kinds, for code points without a name
std::string_view label_kind(UChar32 c) {
    switch (u_charType(c)) {
        case U_CONTROL_CHAR:
            return "control";
        case U_PRIVATE_USE_CHAR:
            return "private-use";
        case U_SURROGATE:
            return "surrogate";
        case U_UNASSIGNED:
            return u_hasBinaryProperty(c, UCHAR_NONCHARACTER_CODE_POINT) ? "noncharacter" : "reserved";
        default:
            return "reserved"; // every other category has a name
    }
}

// ICU's extended names spell some labels differently, such as <lead surrogate-D800> and
// <unassigned-0378>, which leaves only the Name property to ICU
std::string code_point_title(UChar32 c) {
    char name[256];
    UErrorCode status = U_ZERO_ERROR;
    const s32 len = u_charName(c, U_UNICODE_CHAR_NAME, name, static_cast<s32>(sizeof(name)), &status);
    if (U_SUCCESS(status) && len > 0 && len < static_cast<s32>(sizeof(name))) {
        return std::string{name, static_cast<std::size_t>(len)};
    }
    for (const control_alias &entry : CONTROL_ALIASES) {
        if (entry.code_point == c) {
            return std::string{entry.alias};
        }
    }

    std::string label = "<";
    label += label_kind(c);
    label += '-';
    label += hex4(c);
    label += '>';
    return label;
}

// c is no surrogate
void append_utf8(std::string *out, UChar32 c) {
    char buffer[U8_MAX_LENGTH];
    s32 len = 0;
    U8_APPEND_UNSAFE(buffer, len, c);
    out->append(buffer, static_cast<std::size_t>(len));
}

// the text image: printable code points only, a mark on a dotted circle
std::string code_point_image(UChar32 c) {
    constexpr u32 PRINTABLE = U_GC_L_MASK | U_GC_M_MASK | U_GC_N_MASK | U_GC_P_MASK | U_GC_S_MASK;
    const u32 category = U_GET_GC_MASK(c);
    std::string image;
    if ((category & PRINTABLE) == 0) {
        return image;
    }
    if ((category & U_GC_M_MASK) != 0) {
        append_utf8(&image, DOTTED_CIRCLE);
    }
    append_utf8(&image, c);
    return image;
}

void push_code_point(const unicode_state &s, u64 generation, UChar32 c) {
    const std::string notation = "U+" + hex4(c);
    const std::string title = code_point_title(c);
    const std::string image = code_point_image(c);
    // surrogates have no UTF-8 encoding, and a NUL ends the text for most clipboard readers
    std::string character;
    if (c != 0 && !U_IS_SURROGATE(c)) {
        append_utf8(&character, c);
    }
    const std::string copy_character = str_translate(s.host, s.instance, "Copy character");
    const std::string copy_name = str_translate(s.host, s.instance, "Copy name");

    const std::string notation_and_title = notation + ' ' + title;
    const kbl_str payloads[] = {str_from(character), str_from(notation_and_title)};
    kbl_action actions[2] = {};
    u32 action_count = 0;
    const auto add_action = [&actions, &action_count](std::string_view label, const kbl_str *payload) {
        kbl_action &action = actions[action_count++];
        action.label = str_from(label);
        action.kind = KBL_ACTION_COPY;
        action.args = payload;
        action.arg_count = 1;
    };
    if (!character.empty()) {
        add_action(copy_character, &payloads[0]);
    }
    add_action(copy_name, &payloads[1]);

    kbl_item item{};
    item.key = str_from(notation);
    item.title = str_from(title);
    item.subtitle = str_from(notation);
    item.image = str_from(image);
    item.image_kind = KBL_IMAGE_TEXT;
    item.actions = actions;
    item.action_count = action_count;
    s.host->push_items(s.instance, generation, &item, 1);
}

struct name_hit final {
    kbl_filter_rank rank;
    UChar32 code_point;
};

// closer matches first, then ascending code point
bool name_hit_before(const name_hit &a, const name_hit &b) {
    if (a.rank.whole_words != b.rank.whole_words) {
        return a.rank.whole_words > b.rank.whole_words;
    }
    if (a.rank.word_prefixes != b.rank.word_prefixes) {
        return a.rank.word_prefixes > b.rank.word_prefixes;
    }
    return a.code_point < b.code_point;
}

struct name_scan final {
    const unicode_state *s;
    u64 generation;
    kbl_str filter;
    std::vector<name_hit> hits;
    std::size_t next_alias; // the first entry of CONTROL_ALIASES not yet offered
    u32 visited;
    bool stopped; // canceled
};

void offer(name_scan *scan, UChar32 c, std::string_view name) {
    const kbl_str field = str_from(name);
    kbl_filter_rank rank{};
    if (scan->s->host->filter_rank(scan->filter, &field, 1, &rank)) {
        scan->hits.push_back(name_hit{rank, c});
    }
}

// merges the control aliases into ascending code point order, since ICU enumerates only the
// code points that have a Name property
void offer_aliases_below(name_scan *scan, UChar32 limit) {
    while (!scan->stopped &&
           scan->next_alias < std::size(CONTROL_ALIASES) &&
           CONTROL_ALIASES[scan->next_alias].code_point < limit) {
        const control_alias &entry = CONTROL_ALIASES[scan->next_alias++];
        offer(scan, entry.code_point, entry.alias);
    }
}

UBool U_CALLCONV on_char_name(void *context, UChar32 c, UCharNameChoice, const char *name, int32_t length) {
    constexpr u32 CANCEL_CHECK_INTERVAL = 4096;
    name_scan *scan = static_cast<name_scan *>(context);
    if (++scan->visited % CANCEL_CHECK_INTERVAL == 0 &&
        scan->s->host->is_canceled(scan->s->instance, scan->generation)) {
        scan->stopped = true;
    }
    offer_aliases_below(scan, c);
    if (!scan->stopped) {
        offer(scan, c, std::string_view{name, static_cast<std::size_t>(length)});
    }
    return !scan->stopped;
}

void query_by_name(const unicode_state &s, u64 generation, kbl_str filter) {
    const u32 cap = s.host->item_cap(s.instance);
    // matching no fields at all means the filter has no term
    if (cap == 0 || s.host->filter_match(filter, nullptr, 0)) {
        return;
    }
    // the closest matches may come last, which takes a scan over every name
    name_scan scan{&s, generation, filter, {}, 0, 0, false};
    UErrorCode status = U_ZERO_ERROR;
    u_enumCharNames(0, static_cast<UChar32>(MAX_CODE_POINT + 1), on_char_name, &scan, U_UNICODE_CHAR_NAME, &status);
    if (U_FAILURE(status)) {
        const std::string message = std::string{"u_enumCharNames error: "} + u_errorName(status);
        s.host->log(s.instance, str_from(message));
        return;
    }
    offer_aliases_below(&scan, static_cast<UChar32>(MAX_CODE_POINT + 1));
    if (scan.stopped || s.host->is_canceled(s.instance, generation)) {
        return;
    }

    std::vector<name_hit> &hits = scan.hits;
    const std::size_t shown = std::min<std::size_t>(cap, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(shown), hits.end(), name_hit_before);
    for (std::size_t i = 0; i < shown; ++i) {
        push_code_point(s, generation, hits[i].code_point);
    }
}

void query_by_character(const unicode_state &s, u64 generation, std::string_view text) {
    u32 remaining = s.host->item_cap(s.instance);
    // keys are unique within a generation, and a query holds few distinct code points
    std::vector<UChar32> seen;
    const s32 length = static_cast<s32>(text.size());
    s32 offset = 0;
    while (offset < length && remaining > 0) {
        if (s.host->is_canceled(s.instance, generation)) {
            return;
        }
        UChar32 c = 0;
        U8_NEXT(text.data(), offset, length, c);
        // captures are valid UTF-8, this only keeps the decoder's error value out
        if (c < 0 || std::find(seen.begin(), seen.end(), c) != seen.end()) {
            continue;
        }
        seen.push_back(c);
        push_code_point(s, generation, c);
        --remaining;
    }
}

// false for an unknown mode
bool read_mode(const kbl_host *host, kbl_instance *instance, unicode_mode *mode) {
    kbl_str value{};
    if (!host->setting(instance, str_from("mode"), 0, &value) || str_view(value) == "notation") {
        *mode = unicode_mode::notation;
        return true;
    }
    if (str_view(value) == "name") {
        *mode = unicode_mode::name;
        return true;
    }
    if (str_view(value) == "character") {
        *mode = unicode_mode::character;
        return true;
    }
    return false;
}

bool unicode_create(const kbl_host *host, kbl_instance *instance, void **state) {
    unicode_mode mode = unicode_mode::notation;
    if (!read_mode(host, instance, &mode)) {
        host->log(instance, str_from("mode must be \"notation\", \"name\" or \"character\""));
        return false;
    }
    *state = new (std::nothrow) unicode_state{host, instance, mode};
    if (*state == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    return true;
}

void unicode_destroy(void *state) {
    delete static_cast<unicode_state *>(state);
}

void unicode_query(void *state, u64 generation, const kbl_match *match) {
    const unicode_state &s = *static_cast<const unicode_state *>(state);
    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view capture = captured ? str_view(match->captures[1]) : std::string_view{};
    switch (s.mode) {
        case unicode_mode::name:
            query_by_name(s, generation, str_from(capture));
            return;
        case unicode_mode::character:
            query_by_character(s, generation, capture);
            return;
        case unicode_mode::notation:
        default:
            break;
    }
    const std::string_view digits = capture;

    const kbl_arg args[] = {{str_from("digits"), str_from(digits)}};
    u32 value = 0;
    switch (parse_code_point(digits, &value)) {
        case parse_status::ok:
            push_code_point(s, generation, static_cast<UChar32>(value));
            break;
        case parse_status::not_hex:
            str_diagnostic(
                s.host, s.instance, generation, "U+{digits} contains a character that is not a hexadecimal digit",
                args);
            break;
        case parse_status::too_long:
            str_diagnostic(s.host, s.instance, generation, "U+{digits} has more than six hexadecimal digits", args);
            break;
        case parse_status::too_large:
            str_diagnostic(
                s.host, s.instance, generation, "U+{digits} is greater than U+10FFFF (the last code point)", args);
            break;
        case parse_status::empty:
        default:
            break;
    }
}

u32 unicode_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin UNICODE_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("unicode");
    plugin.name = str_from("Unicode");
    plugin.description = str_from("Look up code points by U+ notation, name or character");
    plugin.create = unicode_create;
    plugin.destroy = unicode_destroy;
    plugin.query = unicode_query;
    plugin.invoke = unicode_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &UNICODE_PLUGIN;
}
