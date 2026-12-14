#pragma once

#include "core/types.h"

#include <ares.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct dns_type final {
    std::string_view name;
    ares_dns_rec_type_t value;
};

// the types a lookup takes, in suggestion order
inline constexpr dns_type DNS_TYPES[] = {
    {"A", ARES_REC_TYPE_A},
    {"AAAA", ARES_REC_TYPE_AAAA},
    {"CAA", ARES_REC_TYPE_CAA},
    {"CNAME", ARES_REC_TYPE_CNAME},
    {"MX", ARES_REC_TYPE_MX},
    {"NS", ARES_REC_TYPE_NS},
    {"PTR", ARES_REC_TYPE_PTR},
    {"SOA", ARES_REC_TYPE_SOA},
    {"SRV", ARES_REC_TYPE_SRV},
    {"TXT", ARES_REC_TYPE_TXT},
};

// a pseudo-type that converts a name between its Unicode and ACE forms instead of a lookup.
// suggested after DNS_TYPES in builds with IDN support
inline constexpr std::string_view DNS_IDN_TYPE = "IDN";

#if defined(KBD_LAUNCHER_DNS_ICU)
// name in the other form: ACE when it holds a non-ASCII character, Unicode otherwise. false on a
// conversion error
bool dns_idn_convert(std::string_view name, std::string *out);
#endif

// ASCII case-insensitively, null for an unsupported type
const dns_type *dns_type_find(std::string_view name);

// the IANA mnemonic of a type value, TYPE<n> without one
std::string dns_type_name(u32 value);

// the IANA mnemonic of a response code in uppercase, RCODE<n> without one
std::string dns_rcode_name(u32 rcode);

// the labels of a name in presentation form with \DDD and \<char> escapes decoded. one trailing
// dot is optional, "" and "." are the root without labels. false for a broken escape, an empty
// label, a label above 63 bytes or a name above 255 bytes in wire form
bool dns_name_labels(std::string_view name, std::vector<std::string> *labels);

// the name a lookup sends for domain: the ACE form of a domain with a non-ASCII character, the
// reverse name of an IP literal for PTR, otherwise domain itself. false when that is no valid name
bool dns_query_name(std::string_view domain, ares_dns_rec_type_t type, std::string *out);

// one answer record as the plugin shows it
struct dns_record_row final {
    u32 position;          // in the answer, from 0
    std::string title;     // clean form, names in Unicode where they convert
    std::string ace_title; // clean form, names as received
    std::string subtitle;
    std::string zone_line;
    std::string target;  // the clean target name of a name lookup, empty without one or for "."
    std::string address; // the address of an A or AAAA record, empty otherwise
};

struct dns_rows final {
    std::string outcome; // the response code or NODATA, empty for a response with records of the type
    std::vector<dns_record_row> records;
};

// the rows of a response to a lookup of type for queried_name, the name actually sent. a record
// whose data can't be read is left out and described in skipped
dns_rows dns_response_rows(
    const ares_dns_record_t *response, ares_dns_rec_type_t type, std::string_view queried_name,
    std::vector<std::string> *skipped);

// the text in front of the type of a lookup query that ends with type, ASCII whitespace and domain.
// nullopt when the query doesn't end that way
std::optional<std::string_view> dns_lookup_prefix(
    std::string_view query, std::string_view type, std::string_view domain);

// the completion of a type suggestion. partial is the partial type, which ends the query
std::string dns_suggestion_completion(
    std::string_view query, std::optional<std::string_view> partial, std::string_view type);
