#include "plugins/dns/dns_text.h"

#include "core/str.h"
#include "core/types.h"
#include "core/utf8.h"

#include <ares.h>

#if defined(KBD_LAUNCHER_PLATFORM_WINDOWS)
#include <winsock2.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#if defined(KBD_LAUNCHER_DNS_ICU)
#include <unicode/uidna.h>
#include <unicode/utypes.h>
#endif

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct type_mnemonic final {
    u32 value;
    std::string_view name;
};

// the IANA Resource Record (RR) TYPEs registry without its reserved, unassigned and private use values
constexpr type_mnemonic TYPE_MNEMONICS[] = {
    {1, "A"},
    {2, "NS"},
    {3, "MD"},
    {4, "MF"},
    {5, "CNAME"},
    {6, "SOA"},
    {7, "MB"},
    {8, "MG"},
    {9, "MR"},
    {10, "NULL"},
    {11, "WKS"},
    {12, "PTR"},
    {13, "HINFO"},
    {14, "MINFO"},
    {15, "MX"},
    {16, "TXT"},
    {17, "RP"},
    {18, "AFSDB"},
    {19, "X25"},
    {20, "ISDN"},
    {21, "RT"},
    {22, "NSAP"},
    {23, "NSAP-PTR"},
    {24, "SIG"},
    {25, "KEY"},
    {26, "PX"},
    {27, "GPOS"},
    {28, "AAAA"},
    {29, "LOC"},
    {30, "NXT"},
    {31, "EID"},
    {32, "NIMLOC"},
    {33, "SRV"},
    {34, "ATMA"},
    {35, "NAPTR"},
    {36, "KX"},
    {37, "CERT"},
    {38, "A6"},
    {39, "DNAME"},
    {40, "SINK"},
    {41, "OPT"},
    {42, "APL"},
    {43, "DS"},
    {44, "SSHFP"},
    {45, "IPSECKEY"},
    {46, "RRSIG"},
    {47, "NSEC"},
    {48, "DNSKEY"},
    {49, "DHCID"},
    {50, "NSEC3"},
    {51, "NSEC3PARAM"},
    {52, "TLSA"},
    {53, "SMIMEA"},
    {54, "DELEGPARAM"},
    {55, "HIP"},
    {56, "NINFO"},
    {57, "RKEY"},
    {58, "TALINK"},
    {59, "CDS"},
    {60, "CDNSKEY"},
    {61, "OPENPGPKEY"},
    {62, "CSYNC"},
    {63, "ZONEMD"},
    {64, "SVCB"},
    {65, "HTTPS"},
    {66, "DSYNC"},
    {67, "HHIT"},
    {68, "BRID"},
    {69, "UNECE"},
    {70, "ISO"},
    {99, "SPF"},
    {100, "UINFO"},
    {101, "UID"},
    {102, "GID"},
    {103, "UNSPEC"},
    {104, "NID"},
    {105, "L32"},
    {106, "L64"},
    {107, "LP"},
    {108, "EUI48"},
    {109, "EUI64"},
    {128, "NXNAME"},
    {249, "TKEY"},
    {250, "TSIG"},
    {251, "IXFR"},
    {252, "AXFR"},
    {253, "MAILB"},
    {254, "MAILA"},
    {255, "*"},
    {256, "URI"},
    {257, "CAA"},
    {258, "AVC"},
    {259, "DOA"},
    {260, "AMTRELAY"},
    {261, "RESINFO"},
    {262, "WALLET"},
    {263, "CLA"},
    {264, "IPN"},
    {265, "AIDISCA"},
    {266, "AIINDEX"},
    {32768, "TA"},
    {32769, "DLV"},
    {61440, "DELEG"},
};

// the IANA DNS RCODEs registry in the uppercase spelling DNS tools print, indexed by code. 16 is
// BADVERS, which a response to a query without TSIG carries, rather than BADSIG
constexpr std::string_view RCODE_MNEMONICS[] = {
    "NOERROR",
    "FORMERR",
    "SERVFAIL",
    "NXDOMAIN",
    "NOTIMP",
    "REFUSED",
    "YXDOMAIN",
    "YXRRSET",
    "NXRRSET",
    "NOTAUTH",
    "NOTZONE",
    "DSOTYPENI",
    "",
    "",
    "",
    "",
    "BADVERS",
    "BADKEY",
    "BADTIME",
    "BADMODE",
    "BADNAME",
    "BADALG",
    "BADTRUNC",
    "BADCOOKIE",
};

constexpr std::size_t MAX_LABEL_LEN = 63;
constexpr std::size_t MAX_NAME_WIRE_LEN = 255;
constexpr std::string_view LABEL_ESCAPES = ".\\";
constexpr std::string_view QUOTED_ESCAPES = "\"\\";

enum class text_form {
    clean, // names in Unicode where they convert
    ace,   // clean, names as received
    zone,
};

void append_decimal_escape(std::string *out, u8 byte) {
    out->push_back('\\');
    out->push_back(static_cast<char>('0' + byte / 100));
    out->push_back(static_cast<char>('0' + byte / 10 % 10));
    out->push_back(static_cast<char>('0' + byte % 10));
}

// appends text with ASCII control bytes, DEL and bytes outside valid UTF-8 as \DDD and a backslash
// before every character in escapes. true when anything was escaped
bool append_escaped(std::string *out, std::string_view text, std::string_view escapes) {
    bool escaped = false;
    std::size_t i = 0;
    while (i < text.size()) {
        const std::size_t length = utf8_sequence_length(text, i);
        const u8 byte = static_cast<u8>(text[i]);
        if (length == 0 || byte < 0x20 || byte == 0x7f) {
            append_decimal_escape(out, byte);
            escaped = true;
            ++i;
            continue;
        }
        if (length == 1 && escapes.find(text[i]) != std::string_view::npos) {
            out->push_back('\\');
            escaped = true;
        }
        out->append(text.substr(i, length));
        i += length;
    }
    return escaped;
}

void append_quoted(std::string *out, std::string_view text) {
    out->push_back('"');
    append_escaped(out, text, QUOTED_ESCAPES);
    out->push_back('"');
}

bool ascii_only(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](char c) {
        return static_cast<u8>(c) < 0x80;
    });
}

#if defined(KBD_LAUNCHER_DNS_ICU)
// UTS #46 in either direction. false on any conversion error
bool idna_convert(std::string_view name, bool to_ascii, std::string *out) {
    UErrorCode status = U_ZERO_ERROR;
    UIDNA *idna = uidna_openUTS46(
        UIDNA_NONTRANSITIONAL_TO_ASCII | UIDNA_NONTRANSITIONAL_TO_UNICODE | UIDNA_CHECK_BIDI | UIDNA_CHECK_CONTEXTJ,
        &status);
    if (U_FAILURE(status)) {
        return false;
    }
    const auto guard = scope_guard{[idna] {
        uidna_close(idna);
    }};

    const auto convert = to_ascii ? uidna_nameToASCII_UTF8 : uidna_nameToUnicodeUTF8;
    // names come from queries and responses, both far below the int32_t range
    const int32_t length = static_cast<int32_t>(name.size());
    out->resize(std::max<std::size_t>(name.size() * 2, 64));
    for (;;) {
        UIDNAInfo info = UIDNA_INFO_INITIALIZER;
        status = U_ZERO_ERROR;
        const int32_t written =
            convert(idna, name.data(), length, out->data(), static_cast<int32_t>(out->size()), &info, &status);
        if (status == U_BUFFER_OVERFLOW_ERROR) {
            out->resize(static_cast<std::size_t>(written));
            continue;
        }
        if (U_FAILURE(status) || info.errors != 0) {
            return false;
        }
        out->resize(static_cast<std::size_t>(written));
        return true;
    }
}

bool has_ace_label(const std::vector<std::string> &labels) {
    return std::any_of(labels.begin(), labels.end(), [](const std::string &label) {
        return label.size() >= 4 && str_ascii_iequal(std::string_view{label}.substr(0, 4), "xn--");
    });
}
#endif

// a name from c-ares, which escapes as the presentation format does, in the given form
std::string name_text(std::string_view received, text_form form) {
    std::vector<std::string> labels;
    std::string out;
    if (!dns_name_labels(received, &labels)) {
        // c-ares hands out no such name. shown as received, still one line of valid UTF-8
        append_escaped(&out, received, "");
        return out;
    }

    [[maybe_unused]] bool escaped = false; // read only with IDN support
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (i > 0) {
            out.push_back('.');
        }
        escaped = append_escaped(&out, labels[i], LABEL_ESCAPES) || escaped;
    }

    if (form == text_form::zone) {
        out.push_back('.');
        return out;
    }
    if (labels.empty()) {
        return ".";
    }

#if defined(KBD_LAUNCHER_DNS_ICU)
    std::string unicode;
    if (form == text_form::clean && !escaped && has_ace_label(labels) && idna_convert(out, false, &unicode)) {
        return unicode;
    }
#endif
    return out;
}

// labels compared ASCII case-insensitively, a trailing dot ignored
bool names_equal(std::string_view a, std::string_view b) {
    std::vector<std::string> a_labels;
    std::vector<std::string> b_labels;
    if (!dns_name_labels(a, &a_labels) || !dns_name_labels(b, &b_labels)) {
        return str_ascii_iequal(a, b);
    }
    return std::equal(
        a_labels.begin(), a_labels.end(), b_labels.begin(), b_labels.end(),
        [](const std::string &x, const std::string &y) {
            return str_ascii_iequal(x, y);
        });
}

std::string ipv4_text(const u8 *bytes) {
    std::string out;
    for (u32 i = 0; i < 4; ++i) {
        if (i > 0) {
            out.push_back('.');
        }
        out.append(std::to_string(bytes[i]));
    }
    return out;
}

// RFC 5952: lowercase hex without leading zeros, the longest run of at least two zero groups as
// "::", the first one on a tie, and IPv4-mapped addresses with a dotted quad
std::string ipv6_text(const u8 *bytes) {
    constexpr std::string_view HEX = "0123456789abcdef";
    u32 groups[8];
    for (u32 i = 0; i < 8; ++i) {
        groups[i] = static_cast<u32>(bytes[2 * i]) << 8 | bytes[2 * i + 1];
    }
    const bool mapped = std::all_of(groups, groups + 5, [](u32 g) {
        return g == 0;
    }) && groups[5] == 0xffff;
    const u32 hex_groups = mapped ? 6 : 8;

    u32 best_start = hex_groups;
    u32 best_len = 0;
    for (u32 i = 0; i < hex_groups;) {
        u32 len = 0;
        while (i + len < hex_groups && groups[i + len] == 0) {
            ++len;
        }
        if (len > best_len) {
            best_start = i;
            best_len = len;
        }
        i += len > 0 ? len : 1;
    }
    if (best_len < 2) {
        best_start = hex_groups;
    }

    std::string out;
    for (u32 i = 0; i < hex_groups;) {
        if (i == best_start) {
            out.append("::");
            i += best_len;
            continue;
        }
        if (!out.empty() && out.back() != ':') {
            out.push_back(':');
        }
        bool leading = true;
        for (s32 shift = 12; shift >= 0; shift -= 4) {
            const u32 digit = groups[i] >> shift & 0xf;
            if (digit != 0 || shift == 0 || !leading) {
                out.push_back(HEX[digit]);
                leading = false;
            }
        }
        ++i;
    }
    if (mapped) {
        if (out.back() != ':') {
            out.push_back(':');
        }
        out.append(ipv4_text(bytes + 12));
    }
    return out;
}

std::string generic_text(const u8 *data, std::size_t len) {
    constexpr std::string_view HEX = "0123456789ABCDEF";
    std::string out = "\\# " + std::to_string(len);
    if (len > 0) {
        out.push_back(' ');
        for (std::size_t i = 0; i < len; ++i) {
            out.push_back(HEX[data[i] >> 4]);
            out.push_back(HEX[data[i] & 0xf]);
        }
    }
    return out;
}

std::string str_or_empty(const char *text) {
    return text != nullptr ? std::string{text} : std::string{};
}

std::string rr_name(const ares_dns_rr_t *rr, ares_dns_rr_key_t key, text_form form) {
    return name_text(str_or_empty(ares_dns_rr_get_str(rr, key)), form);
}

// the key of the name a lookup follows, 0 for a type without one
ares_dns_rr_key_t target_key(ares_dns_rec_type_t type) {
    switch (type) {
        case ARES_REC_TYPE_CNAME:
            return ARES_RR_CNAME_CNAME;
        case ARES_REC_TYPE_NS:
            return ARES_RR_NS_NSDNAME;
        case ARES_REC_TYPE_PTR:
            return ARES_RR_PTR_DNAME;
        case ARES_REC_TYPE_MX:
            return ARES_RR_MX_EXCHANGE;
        case ARES_REC_TYPE_SRV:
            return ARES_RR_SRV_TARGET;
        default:
            return static_cast<ares_dns_rr_key_t>(0);
    }
}

// the record data in the given form. false for a type c-ares parses into fields that the plugin
// doesn't read, which takes the raw data of a second parse instead
bool record_data(const ares_dns_rr_t *rr, text_form form, std::string *out) {
    const auto u16_text = [rr](ares_dns_rr_key_t key) {
        return std::to_string(ares_dns_rr_get_u16(rr, key));
    };
    const auto u32_text = [rr](ares_dns_rr_key_t key) {
        return std::to_string(ares_dns_rr_get_u32(rr, key));
    };

    switch (ares_dns_rr_get_type(rr)) {
        case ARES_REC_TYPE_A: {
            const in_addr *addr = ares_dns_rr_get_addr(rr, ARES_RR_A_ADDR);
            // in_addr holds the address in network order, which reads as its four bytes
            *out = addr != nullptr ? ipv4_text(reinterpret_cast<const u8 *>(addr)) : std::string{};
            return true;
        }
        case ARES_REC_TYPE_AAAA: {
            const ares_in6_addr *addr = ares_dns_rr_get_addr6(rr, ARES_RR_AAAA_ADDR);
            *out = addr != nullptr ? ipv6_text(addr->_S6_un._S6_u8) : std::string{};
            return true;
        }
        case ARES_REC_TYPE_CNAME:
        case ARES_REC_TYPE_NS:
        case ARES_REC_TYPE_PTR:
            *out = rr_name(rr, target_key(ares_dns_rr_get_type(rr)), form);
            return true;
        case ARES_REC_TYPE_MX:
            *out = u16_text(ARES_RR_MX_PREFERENCE) + " " + rr_name(rr, ARES_RR_MX_EXCHANGE, form);
            return true;
        case ARES_REC_TYPE_SRV:
            *out = u16_text(ARES_RR_SRV_PRIORITY) +
                   " " +
                   u16_text(ARES_RR_SRV_WEIGHT) +
                   " " +
                   u16_text(ARES_RR_SRV_PORT) +
                   " " +
                   rr_name(rr, ARES_RR_SRV_TARGET, form);
            return true;
        case ARES_REC_TYPE_SOA:
            *out = rr_name(rr, ARES_RR_SOA_MNAME, form) +
                   " " +
                   rr_name(rr, ARES_RR_SOA_RNAME, form) +
                   " " +
                   u32_text(ARES_RR_SOA_SERIAL) +
                   " " +
                   u32_text(ARES_RR_SOA_REFRESH) +
                   " " +
                   u32_text(ARES_RR_SOA_RETRY) +
                   " " +
                   u32_text(ARES_RR_SOA_EXPIRE) +
                   " " +
                   u32_text(ARES_RR_SOA_MINIMUM);
            return true;
        case ARES_REC_TYPE_CAA: {
            *out = std::to_string(ares_dns_rr_get_u8(rr, ARES_RR_CAA_CRITICAL)) + " ";
            append_escaped(out, str_or_empty(ares_dns_rr_get_str(rr, ARES_RR_CAA_TAG)), "");
            out->push_back(' ');
            std::size_t len = 0;
            const unsigned char *value = ares_dns_rr_get_bin(rr, ARES_RR_CAA_VALUE, &len);
            // binary data reads as the bytes it holds
            append_quoted(out, value != nullptr ? std::string_view{reinterpret_cast<const char *>(value), len} : "");
            return true;
        }
        case ARES_REC_TYPE_TXT: {
            out->clear();
            std::string joined;
            const std::size_t count = ares_dns_rr_get_abin_cnt(rr, ARES_RR_TXT_DATA);
            for (std::size_t i = 0; i < count; ++i) {
                std::size_t len = 0;
                const unsigned char *data = ares_dns_rr_get_abin(rr, ARES_RR_TXT_DATA, i, &len);
                const std::string_view text =
                    data != nullptr ? std::string_view{reinterpret_cast<const char *>(data), len} : "";
                if (form == text_form::zone) {
                    if (i > 0) {
                        out->push_back(' ');
                    }
                    append_quoted(out, text);
                } else {
                    joined.append(text);
                }
            }
            // joined first, which reassembles a UTF-8 sequence split across strings
            if (form != text_form::zone) {
                append_escaped(out, joined, "");
            }
            return true;
        }
        case ARES_REC_TYPE_RAW_RR: {
            std::size_t len = 0;
            const unsigned char *data = ares_dns_rr_get_bin(rr, ARES_RR_RAW_RR_DATA, &len);
            *out = generic_text(data, data != nullptr ? len : 0);
            return true;
        }
        default:
            return false;
    }
}

u32 rr_type_value(const ares_dns_rr_t *rr) {
    const ares_dns_rec_type_t type = ares_dns_rr_get_type(rr);
    return type == ARES_REC_TYPE_RAW_RR ? ares_dns_rr_get_u16(rr, ARES_RR_RAW_RR_TYPE) : static_cast<u32>(type);
}

// a response in wire format, written once c-ares parsed a record into fields the plugin doesn't read
struct response_wire final {
    unsigned char *data = nullptr; // freed by the owner with ares_free_string
    std::size_t len = 0;
};

// advances pos past a name in wire format, false when it runs past the message
bool skip_wire_name(const response_wire &wire, std::size_t *pos) {
    while (*pos < wire.len) {
        const u8 len = wire.data[*pos];
        if (len == 0) {
            *pos += 1;
            return true;
        }
        // a compression pointer ends the name
        if ((len & 0xc0) == 0xc0) {
            *pos += 2;
            return *pos <= wire.len;
        }
        *pos += 1 + len;
    }
    return false;
}

u32 wire_u16(const response_wire &wire, std::size_t pos) {
    return static_cast<u32>(wire.data[pos]) << 8 | wire.data[pos + 1];
}

// the RDATA of answer record index as the wire format holds it. false when the message ends early
bool answer_rdata(const response_wire &wire, std::size_t index, std::string *out) {
    constexpr std::size_t HEADER_LEN = 12;
    constexpr std::size_t QUESTION_FIXED_LEN = 4; // type, class
    constexpr std::size_t RR_FIXED_LEN = 10;      // type, class, TTL, RDATA length
    if (wire.len < HEADER_LEN) {
        return false;
    }
    const u32 questions = wire_u16(wire, 4);
    std::size_t pos = HEADER_LEN;
    for (u32 i = 0; i < questions; ++i) {
        if (!skip_wire_name(wire, &pos)) {
            return false;
        }
        pos += QUESTION_FIXED_LEN;
    }
    for (std::size_t i = 0;; ++i) {
        if (!skip_wire_name(wire, &pos) || wire.len - pos < RR_FIXED_LEN) {
            return false;
        }
        const std::size_t rdata_len = wire_u16(wire, pos + 8);
        pos += RR_FIXED_LEN;
        if (wire.len - pos < rdata_len) {
            return false;
        }
        if (i == index) {
            // the bytes are the record data
            out->assign(reinterpret_cast<const char *>(wire.data + pos), rdata_len);
            return true;
        }
        pos += rdata_len;
    }
}

// rdata holds the RDATA of a record that record_data can't read, null otherwise
dns_record_row record_row(
    const ares_dns_rr_t *rr, const std::string *rdata, u32 position, ares_dns_rec_type_t queried_type,
    std::string_view queried_name) {
    dns_record_row row;
    row.position = position;
    std::string zone_data;
    if (rdata != nullptr) {
        // RDATA is the bytes it holds
        row.title = generic_text(reinterpret_cast<const u8 *>(rdata->data()), rdata->size());
        row.ace_title = row.title;
        zone_data = row.title;
    } else {
        record_data(rr, text_form::clean, &row.title);
        record_data(rr, text_form::ace, &row.ace_title);
        record_data(rr, text_form::zone, &zone_data);
    }

    const u32 type = rr_type_value(rr);
    const std::string type_name = dns_type_name(type);
    const std::string owner = str_or_empty(ares_dns_rr_get_name(rr));

    std::vector<std::string> parts;
    if (type != static_cast<u32>(queried_type) || !names_equal(owner, queried_name)) {
        parts.push_back(type_name);
        parts.push_back(name_text(owner, text_form::clean));
    }
    if (row.ace_title != row.title) {
        parts.push_back(row.ace_title);
    }
    for (const std::string &part : parts) {
        if (!row.subtitle.empty()) {
            row.subtitle.append(STR_SUBTITLE_SEPARATOR);
        }
        row.subtitle.append(part);
    }

    row.zone_line = name_text(owner, text_form::zone) +
                    " " +
                    std::to_string(ares_dns_rr_get_ttl(rr)) +
                    " IN " +
                    type_name +
                    " " +
                    zone_data;

    const ares_dns_rec_type_t native = ares_dns_rr_get_type(rr);
    const ares_dns_rr_key_t key = target_key(native);
    if (key != 0) {
        row.target = rr_name(rr, key, text_form::clean);
        // a null MX or an SRV service that is not available
        if (row.target == ".") {
            row.target.clear();
        }
    }
    if (native == ARES_REC_TYPE_A || native == ARES_REC_TYPE_AAAA) {
        row.address = row.title;
    }
    return row;
}

// the reverse name of an IPv4 or IPv6 literal, empty for any other text
std::string reverse_name(std::string_view domain) {
    const std::string text{domain};
    ares_addr addr{};
    if (ares_inet_pton(AF_INET, text.c_str(), &addr.addr.addr4) == 1) {
        addr.family = AF_INET;
    } else if (ares_inet_pton(AF_INET6, text.c_str(), &addr.addr.addr6) == 1) {
        addr.family = AF_INET6;
    } else {
        return {};
    }
    char *ptr = ares_dns_addr_to_ptr(&addr);
    if (ptr == nullptr) {
        return {};
    }
    std::string out = ptr;
    ares_free_string(ptr);
    return out;
}

} // namespace

const dns_type *dns_type_find(std::string_view name) {
    for (const dns_type &type : DNS_TYPES) {
        if (str_ascii_iequal(type.name, name)) {
            return &type;
        }
    }
    return nullptr;
}

std::string dns_type_name(u32 value) {
    for (const type_mnemonic &type : TYPE_MNEMONICS) {
        if (type.value == value) {
            return std::string{type.name};
        }
    }
    return "TYPE" + std::to_string(value);
}

std::string dns_rcode_name(u32 rcode) {
    if (rcode < std::size(RCODE_MNEMONICS) && !RCODE_MNEMONICS[rcode].empty()) {
        return std::string{RCODE_MNEMONICS[rcode]};
    }
    return "RCODE" + std::to_string(rcode);
}

bool dns_name_labels(std::string_view name, std::vector<std::string> *labels) {
    labels->clear();
    if (name.empty() || name == ".") {
        return true;
    }

    std::string label;
    std::size_t wire_len = 1; // the root label
    bool ended = false;       // by an unescaped dot
    const auto close_label = [labels, &label, &wire_len]() {
        if (label.empty() || label.size() > MAX_LABEL_LEN) {
            return false;
        }
        wire_len += label.size() + 1;
        labels->push_back(std::move(label));
        label.clear();
        return true;
    };

    std::size_t i = 0;
    while (i < name.size()) {
        const char c = name[i];
        if (c == '.') {
            if (!close_label()) {
                return false;
            }
            ended = true;
            ++i;
            continue;
        }
        ended = false;
        if (c != '\\') {
            label.push_back(c);
            ++i;
            continue;
        }
        if (i + 1 >= name.size()) {
            return false;
        }
        if (!str_ascii_digit(name[i + 1])) {
            label.push_back(name[i + 1]);
            i += 2;
            continue;
        }
        if (name.size() - i < 4 || !str_ascii_digit(name[i + 2]) || !str_ascii_digit(name[i + 3])) {
            return false;
        }
        const u32 value = static_cast<u32>(name[i + 1] - '0') * 100 +
                          static_cast<u32>(name[i + 2] - '0') * 10 +
                          static_cast<u32>(name[i + 3] - '0');
        if (value > 255) {
            return false;
        }
        label.push_back(static_cast<char>(value));
        i += 4;
    }
    if (!ended && !close_label()) {
        return false;
    }
    return wire_len <= MAX_NAME_WIRE_LEN;
}

#if defined(KBD_LAUNCHER_DNS_ICU)
bool dns_idn_convert(std::string_view name, std::string *out) {
    return idna_convert(name, !ascii_only(name), out);
}
#endif

bool dns_query_name(std::string_view domain, ares_dns_rec_type_t type, std::string *out) {
    if (!ascii_only(domain)) {
#if defined(KBD_LAUNCHER_DNS_ICU)
        if (!idna_convert(domain, true, out)) {
            return false;
        }
#else
        return false;
#endif
    } else {
        *out = domain;
        if (type == ARES_REC_TYPE_PTR) {
            const std::string reverse = reverse_name(domain);
            if (!reverse.empty()) {
                *out = reverse;
            }
        }
    }
    std::vector<std::string> labels;
    return dns_name_labels(*out, &labels);
}

dns_rows dns_response_rows(
    const ares_dns_record_t *response, ares_dns_rec_type_t type, std::string_view queried_name,
    std::vector<std::string> *skipped) {
    dns_rows rows;
    response_wire wire;
    bool written = false;
    const auto wire_guard = scope_guard{[&wire] {
        ares_free_string(wire.data);
    }};

    bool has_type = false;
    const std::size_t count = ares_dns_record_rr_cnt(response, ARES_SECTION_ANSWER);
    for (std::size_t i = 0; i < count; ++i) {
        const ares_dns_rr_t *rr = ares_dns_record_rr_get_const(response, ARES_SECTION_ANSWER, i);
        if (rr == nullptr) {
            continue;
        }
        const u32 value = rr_type_value(rr);
        has_type = has_type || value == static_cast<u32>(type);

        std::string probe;
        if (record_data(rr, text_form::ace, &probe)) {
            rows.records.push_back(record_row(rr, nullptr, static_cast<u32>(i), type, queried_name));
            continue;
        }

        // c-ares wrote the record's fields from the RDATA it parsed, which writing gives back
        if (!written) {
            written = ares_dns_write(response, &wire.data, &wire.len) == ARES_SUCCESS;
        }
        std::string rdata;
        if (!written || !answer_rdata(wire, i, &rdata)) {
            skipped->push_back(
                "cannot read the data of answer record " + std::to_string(i) + " of type " + dns_type_name(value));
            continue;
        }
        rows.records.push_back(record_row(rr, &rdata, static_cast<u32>(i), type, queried_name));
    }

    const u32 rcode = static_cast<u32>(ares_dns_record_get_rcode(response));
    if (rcode != ARES_RCODE_NOERROR) {
        rows.outcome = dns_rcode_name(rcode);
    } else if (!has_type) {
        rows.outcome = "NODATA";
    }
    return rows;
}

std::optional<std::string_view> dns_lookup_prefix(
    std::string_view query, std::string_view type, std::string_view domain) {
    if (domain.empty() || type.empty() || !query.ends_with(domain)) {
        return std::nullopt;
    }
    query.remove_suffix(domain.size());
    if (query.empty() || !str_ascii_space(query.back())) {
        return std::nullopt;
    }
    while (!query.empty() && str_ascii_space(query.back())) {
        query.remove_suffix(1);
    }
    if (!query.ends_with(type)) {
        return std::nullopt;
    }
    query.remove_suffix(type.size());
    return query;
}

std::string dns_suggestion_completion(
    std::string_view query, std::optional<std::string_view> partial, std::string_view type) {
    std::string out;
    if (partial.has_value() && query.ends_with(*partial)) {
        out = query.substr(0, query.size() - partial->size());
    } else {
        while (!query.empty() && str_ascii_space(query.back())) {
            query.remove_suffix(1);
        }
        out = query;
        out.push_back(' ');
    }
    out.append(type);
    out.push_back(' ');
    return out;
}
