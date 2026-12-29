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

inline constexpr std::string_view DNS_IDN_TYPE = "IDN";

bool dns_idn_convert(std::string_view name, std::string *out);

const dns_type *dns_type_find(std::string_view name);

std::string dns_type_name(u32 value);
std::string dns_rcode_name(u32 rcode);

bool dns_name_labels(std::string_view name, std::vector<std::string> *labels);
bool dns_query_name(std::string_view domain, ares_dns_rec_type_t type, std::string *out);

struct dns_record_row final {
    u32 position;
    std::string title;
    std::string ace_title;
    std::string subtitle;
    std::string zone_line;
    std::string target;
    std::string address;
};

struct dns_rows final {
    std::string outcome;
    std::vector<dns_record_row> records;
};

dns_rows dns_response_rows(
    const ares_dns_record_t *response, ares_dns_rec_type_t type, std::string_view queried_name,
    std::vector<std::string> *skipped);

std::optional<std::string_view> dns_lookup_prefix(
    std::string_view query, std::string_view type, std::string_view domain);

std::string dns_suggestion_completion(
    std::string_view query, std::optional<std::string_view> partial, std::string_view type);
