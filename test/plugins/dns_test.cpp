#include "core/plugin_abi.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"
#include "plugins/dns/dns_text.h"
#include "test_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <ares.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using settings_list = std::vector<std::pair<std::string, std::string>>;

bool refused(settings_list settings) {
    test_recorder rec;
    rec.plugin = "dns";
    rec.settings = std::move(settings);
    return test_plugin_create_fails(&rec);
}

// one query through the suggestion trigger, whose only group is the partial type
test_recorder suggestions(std::string_view query, std::optional<std::string_view> partial) {
    test_recorder rec;
    rec.plugin = "dns";
    test_run_plugin_match(&rec, query, partial);
    return rec;
}

// one query through the lookup trigger with type and domain as groups 1 and 2
test_recorder lookup(std::string_view query, std::string_view type, std::string_view domain) {
    test_recorder rec;
    rec.plugin = "dns";
    test_plugin_session session{&rec};
    const std::string full{query};
    const kbl_str captures[] = {str_from(full), str_from(type), str_from(domain)};
    const bool capture_set[] = {true, true, true};
    const kbl_match match{str_from(full), 0, captures, capture_set, 3};
    session.plugin->query(session.state, 1, &match);
    CHECK(rec.errors.empty());
    return rec;
}

// a response under construction, destroyed on scope exit
struct test_response final {
    ares_dns_record_t *rec = nullptr;

    explicit test_response(ares_dns_rcode_t rcode = ARES_RCODE_NOERROR) {
        REQUIRE(ares_dns_record_create(&this->rec, 0, ARES_FLAG_QR, ARES_OPCODE_QUERY, rcode) == ARES_SUCCESS);
    }

    ~test_response() {
        ares_dns_record_destroy(this->rec);
    }

    test_response(const test_response &) = delete;
    test_response &operator=(const test_response &) = delete;

    ares_dns_rr_t *add(std::string_view owner, ares_dns_rec_type_t type, unsigned int ttl = 300) {
        ares_dns_rr_t *rr = nullptr;
        const std::string name{owner};
        REQUIRE(
            ares_dns_record_rr_add(&rr, this->rec, ARES_SECTION_ANSWER, name.c_str(), type, ARES_CLASS_IN, ttl) ==
            ARES_SUCCESS);
        return rr;
    }

    void add_name(std::string_view owner, ares_dns_rec_type_t type, ares_dns_rr_key_t key, std::string_view target) {
        const std::string value{target};
        REQUIRE(ares_dns_rr_set_str(this->add(owner, type), key, value.c_str()) == ARES_SUCCESS);
    }

    void add_a(std::string_view owner, const char *address) {
        in_addr addr{};
        REQUIRE(ares_inet_pton(AF_INET, address, &addr) == 1);
        REQUIRE(ares_dns_rr_set_addr(this->add(owner, ARES_REC_TYPE_A), ARES_RR_A_ADDR, &addr) == ARES_SUCCESS);
    }

    void add_aaaa(std::string_view owner, const char *address) {
        ares_in6_addr addr{};
        REQUIRE(ares_inet_pton(AF_INET6, address, &addr) == 1);
        REQUIRE(ares_dns_rr_set_addr6(this->add(owner, ARES_REC_TYPE_AAAA), ARES_RR_AAAA_ADDR, &addr) == ARES_SUCCESS);
    }

    void add_mx(std::string_view owner, unsigned short preference, const char *exchange) {
        ares_dns_rr_t *rr = this->add(owner, ARES_REC_TYPE_MX);
        REQUIRE(ares_dns_rr_set_u16(rr, ARES_RR_MX_PREFERENCE, preference) == ARES_SUCCESS);
        REQUIRE(ares_dns_rr_set_str(rr, ARES_RR_MX_EXCHANGE, exchange) == ARES_SUCCESS);
    }

    void add_txt(std::string_view owner, const std::vector<std::string_view> &strings) {
        ares_dns_rr_t *rr = this->add(owner, ARES_REC_TYPE_TXT);
        for (const std::string_view text : strings) {
            // the strings are the bytes they hold
            const auto *bytes = reinterpret_cast<const unsigned char *>(text.data());
            REQUIRE(ares_dns_rr_add_abin(rr, ARES_RR_TXT_DATA, bytes, text.size()) == ARES_SUCCESS);
        }
    }

    void add_raw(std::string_view owner, unsigned short type, const std::vector<unsigned char> &data) {
        ares_dns_rr_t *rr = this->add(owner, ARES_REC_TYPE_RAW_RR);
        REQUIRE(ares_dns_rr_set_u16(rr, ARES_RR_RAW_RR_TYPE, type) == ARES_SUCCESS);
        REQUIRE(ares_dns_rr_set_bin(rr, ARES_RR_RAW_RR_DATA, data.data(), data.size()) == ARES_SUCCESS);
    }
};

dns_rows rows_of(const test_response &response, ares_dns_rec_type_t type, std::string_view queried_name) {
    std::vector<std::string> skipped;
    dns_rows rows = dns_response_rows(response.rec, type, queried_name, &skipped);
    CHECK(skipped.empty());
    return rows;
}

// the single record of a response to a lookup of the record's own type and owner
dns_record_row only_row(const test_response &response, ares_dns_rec_type_t type, std::string_view queried_name) {
    const dns_rows rows = rows_of(response, type, queried_name);
    REQUIRE(rows.records.size() == 1);
    return rows.records[0];
}

std::vector<std::string> titles_of(const std::vector<result_item> &items) {
    std::vector<std::string> titles;
    for (const result_item &item : items) {
        titles.push_back(item.title);
    }
    return titles;
}

const std::string DOT = std::string{STR_SUBTITLE_SEPARATOR};

} // namespace

TEST_CASE("dns: create refuses invalid settings", "[plugins][dns]") {
    CHECK(refused({{"debounce_ms", "soon"}}));
    CHECK(refused({{"timeout_ms", "0"}}));
    CHECK(refused({{"icon", ""}}));

    CHECK_FALSE(refused({}));
    CHECK_FALSE(refused({{"debounce_ms", "0"}, {"timeout_ms", "500"}, {"icon", "~/dns.png"}}));
}

TEST_CASE("dns: suggestions list the types that start with the partial type", "[plugins][dns]") {
    std::vector<std::string> types{"A", "AAAA", "CAA", "CNAME", "MX", "NS", "PTR", "SOA", "SRV", "TXT"};
#if defined(KBD_LAUNCHER_DNS_ICU)
    types.emplace_back("IDN");
#endif
    const test_recorder all = suggestions("dns", std::nullopt);
    CHECK(all.layout == section_layout::list);
    CHECK(titles_of(all.items) == types);
#if defined(KBD_LAUNCHER_DNS_ICU)
    CHECK(all.items.back().subtitle == "Convert between Unicode and punycode without a lookup");
    CHECK(suggestions("dns i", "i").items[0].completion == "dns IDN ");
#endif
    CHECK(all.items[4].completion == "dns MX ");
    CHECK(all.items[4].subtitle.empty());
    CHECK(all.items[4].actions.empty());
    CHECK(all.items[4].image == item_image{image_kind::icon, "internet-services"});

    CHECK(suggestions("dns  ", "").items.size() == types.size());
    CHECK(suggestions("dns  ", "").items[0].completion == "dns  A ");

    const test_recorder c = suggestions("dns c", "c");
    CHECK(titles_of(c.items) == std::vector<std::string>{"CAA", "CNAME"});
    CHECK(c.items[1].completion == "dns CNAME ");

    CHECK(suggestions("dns aA", "aA").items[0].completion == "dns AAAA ");
    CHECK(suggestions("dns x", "x").items.empty());
}

TEST_CASE("dns: an unknown type or an invalid name reports a diagnostic without a lookup", "[plugins][dns]") {
    const test_recorder unknown = lookup("dns HINFO example.com", "HINFO", "example.com");
    CHECK(unknown.items.empty());
    CHECK(unknown.diagnostics == std::vector<std::string>{"Unknown record type HINFO"});

    const std::string_view domains[] = {"a..example", ".example", "bad\\escape\\", "x\\300y"};
    for (const std::string_view domain : domains) {
        const std::string query = "dns a " + std::string{domain};
        const test_recorder invalid = lookup(query, "a", domain);
        CHECK(invalid.items.empty());
        CHECK(invalid.diagnostics == std::vector<std::string>{std::string{domain} + " is not a valid domain name"});
    }

    const std::string long_label(64, 'a');
    const test_recorder too_long = lookup("dns a " + long_label, "a", long_label);
    CHECK(too_long.diagnostics.size() == 1);
}

TEST_CASE("dns: an outcome item precedes the records unless the answer holds the queried type", "[plugins][dns]") {
    const test_response nxdomain{ARES_RCODE_NXDOMAIN};
    const dns_rows nx = rows_of(nxdomain, ARES_REC_TYPE_A, "missing.example");
    CHECK(nx.outcome == "NXDOMAIN");
    CHECK(nx.records.empty());

    test_response alias_only;
    alias_only.add_name("www.example.com", ARES_REC_TYPE_CNAME, ARES_RR_CNAME_CNAME, "example.net");
    const dns_rows nodata = rows_of(alias_only, ARES_REC_TYPE_AAAA, "www.example.com");
    CHECK(nodata.outcome == "NODATA");
    CHECK(nodata.records.size() == 1);

    test_response answered;
    answered.add_a("example.com", "192.0.2.1");
    CHECK(rows_of(answered, ARES_REC_TYPE_A, "example.com").outcome.empty());
}

TEST_CASE("dns: the subtitle shows type and owner of records for another type or name", "[plugins][dns]") {
    test_response response;
    response.add_name("www.example.com", ARES_REC_TYPE_CNAME, ARES_RR_CNAME_CNAME, "example.net");
    response.add_a("example.net", "192.0.2.1");
    response.add_a("WWW.Example.COM", "192.0.2.2");

    const dns_rows rows = rows_of(response, ARES_REC_TYPE_A, "www.example.com.");
    REQUIRE(rows.records.size() == 3);
    CHECK(rows.records[0].position == 0);
    CHECK(rows.records[0].title == "example.net");
    CHECK(rows.records[0].subtitle == "CNAME" + DOT + "www.example.com");
    CHECK(rows.records[0].zone_line == "www.example.com. 300 IN CNAME example.net.");
    CHECK(rows.records[1].subtitle == "A" + DOT + "example.net");
    CHECK(rows.records[2].subtitle.empty());
}

TEST_CASE("dns: record data follows the clean and zone forms per type", "[plugins][dns]") {
    const auto check_aaaa = [](const char *address, std::string_view expected) {
        test_response response;
        response.add_aaaa("example.com", address);
        CHECK(only_row(response, ARES_REC_TYPE_AAAA, "example.com").title == expected);
    };
    check_aaaa("2001:0db8:0000:0000:0000:0000:0000:0001", "2001:db8::1");
    check_aaaa("2001:db8:0:1:1:1:1:1", "2001:db8:0:1:1:1:1:1");
    check_aaaa("2001:db8:0:0:1:0:0:1", "2001:db8::1:0:0:1");
    check_aaaa("::", "::");
    check_aaaa("::ffff:192.0.2.1", "::ffff:192.0.2.1");

    test_response mx;
    mx.add_mx("example.com", 10, "mail.example.com");
    const dns_record_row mx_row = only_row(mx, ARES_REC_TYPE_MX, "example.com");
    CHECK(mx_row.title == "10 mail.example.com");
    CHECK(mx_row.zone_line == "example.com. 300 IN MX 10 mail.example.com.");

    test_response srv;
    ares_dns_rr_t *srv_rr = srv.add("_sip._tcp.example.com", ARES_REC_TYPE_SRV, 60);
    REQUIRE(ares_dns_rr_set_u16(srv_rr, ARES_RR_SRV_PRIORITY, 1) == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_u16(srv_rr, ARES_RR_SRV_WEIGHT, 5) == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_u16(srv_rr, ARES_RR_SRV_PORT, 5060) == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_str(srv_rr, ARES_RR_SRV_TARGET, "sip.example.com") == ARES_SUCCESS);
    const dns_record_row srv_row = only_row(srv, ARES_REC_TYPE_SRV, "_sip._tcp.example.com");
    CHECK(srv_row.title == "1 5 5060 sip.example.com");
    CHECK(srv_row.zone_line == "_sip._tcp.example.com. 60 IN SRV 1 5 5060 sip.example.com.");

    test_response soa;
    ares_dns_rr_t *soa_rr = soa.add("example.com", ARES_REC_TYPE_SOA, 3600);
    REQUIRE(ares_dns_rr_set_str(soa_rr, ARES_RR_SOA_MNAME, "ns.example.com") == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_str(soa_rr, ARES_RR_SOA_RNAME, "host\\.master.example.com") == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_u32(soa_rr, ARES_RR_SOA_SERIAL, 2026121401) == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_u32(soa_rr, ARES_RR_SOA_REFRESH, 7200) == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_u32(soa_rr, ARES_RR_SOA_RETRY, 900) == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_u32(soa_rr, ARES_RR_SOA_EXPIRE, 1209600) == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_u32(soa_rr, ARES_RR_SOA_MINIMUM, 300) == ARES_SUCCESS);
    CHECK(
        only_row(soa, ARES_REC_TYPE_SOA, "example.com").title ==
        "ns.example.com host\\.master.example.com 2026121401 7200 900 1209600 300");

    test_response caa;
    ares_dns_rr_t *caa_rr = caa.add("example.com", ARES_REC_TYPE_CAA);
    constexpr std::string_view VALUE = "ca.example; \"x\"\\";
    REQUIRE(ares_dns_rr_set_u8(caa_rr, ARES_RR_CAA_CRITICAL, 128) == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_str(caa_rr, ARES_RR_CAA_TAG, "issue") == ARES_SUCCESS);
    // the value is the bytes it holds
    REQUIRE(
        ares_dns_rr_set_bin(
            caa_rr, ARES_RR_CAA_VALUE, reinterpret_cast<const unsigned char *>(VALUE.data()), VALUE.size()) ==
        ARES_SUCCESS);
    const dns_record_row caa_row = only_row(caa, ARES_REC_TYPE_CAA, "example.com");
    CHECK(caa_row.title == "128 issue \"ca.example; \\\"x\\\"\\\\\"");
    CHECK(caa_row.zone_line == "example.com. 300 IN CAA " + caa_row.title);
}

TEST_CASE("dns: TXT strings join in titles and stay quoted in zone lines", "[plugins][dns]") {
    test_response response;
    // "\xC3" and "\xA9" are the halves of U+00E9, split across strings
    response.add_txt(
        "example.com", {"v=DKIM1; k=rsa; p=AB\xC3",
                           "\xA9"
                           "CD\\\"",
                           std::string_view{"\t\x7f\xff", 3}});
    const dns_record_row row = only_row(response, ARES_REC_TYPE_TXT, "example.com");
    CHECK(
        row.title == "v=DKIM1; k=rsa; p=AB\xC3\xA9"
                     "CD\\\"\\009\\127\\255");
    CHECK(
        row.zone_line ==
        "example.com. 300 IN TXT \"v=DKIM1; k=rsa; p=AB\\195\" \"\\169CD\\\\\\\"\" \"\\009\\127\\255\"");
}

TEST_CASE("dns: names keep their escapes", "[plugins][dns]") {
    test_response response;
    response.add_name("a\\.b.example", ARES_REC_TYPE_PTR, ARES_RR_PTR_DNAME, "back\\\\slash.x\\001y.example");
    const dns_record_row row = only_row(response, ARES_REC_TYPE_PTR, "a\\.b.example");
    CHECK(row.title == "back\\\\slash.x\\001y.example");
    CHECK(row.subtitle.empty());
    CHECK(row.zone_line == "a\\.b.example. 300 IN PTR back\\\\slash.x\\001y.example.");

    test_response root;
    root.add_mx("example.com", 0, "");
    const dns_record_row null_mx = only_row(root, ARES_REC_TYPE_MX, "example.com");
    CHECK(null_mx.title == "0 .");
    CHECK(null_mx.zone_line == "example.com. 300 IN MX 0 .");
}

TEST_CASE("dns: records without a supported form use the generic form", "[plugins][dns]") {
    test_response response;
    response.add_raw("old.example", 39, {0x03, 'n', 'e', 'w', 0x00});
    response.add_raw("old.example", 65000, {0xab});
    ares_dns_rr_t *hinfo = response.add("old.example", ARES_REC_TYPE_HINFO);
    REQUIRE(ares_dns_rr_set_str(hinfo, ARES_RR_HINFO_CPU, "x") == ARES_SUCCESS);
    REQUIRE(ares_dns_rr_set_str(hinfo, ARES_RR_HINFO_OS, "y") == ARES_SUCCESS);

    const dns_rows rows = rows_of(response, ARES_REC_TYPE_CNAME, "old.example");
    REQUIRE(rows.records.size() == 3);
    CHECK(rows.records[0].title == "\\# 5 036E657700");
    CHECK(rows.records[0].subtitle == "DNAME" + DOT + "old.example");
    CHECK(rows.records[0].zone_line == "old.example. 300 IN DNAME \\# 5 036E657700");
    CHECK(rows.records[1].zone_line == "old.example. 300 IN TYPE65000 \\# 1 AB");
    CHECK(rows.records[2].title == "\\# 4 01780179");
    CHECK(rows.records[2].subtitle == "HINFO" + DOT + "old.example");
}

TEST_CASE("dns: name targets and addresses lead to follow-up lookups", "[plugins][dns]") {
    test_response response;
    response.add_mx("example.com", 10, "mail.example.com");
    response.add_mx("example.com", 0, "");
    response.add_a("example.com", "192.0.2.1");
    const dns_rows rows = rows_of(response, ARES_REC_TYPE_MX, "example.com");
    REQUIRE(rows.records.size() == 3);
    CHECK(rows.records[0].target == "mail.example.com");
    CHECK(rows.records[0].address.empty());
    CHECK(rows.records[1].target.empty());
    CHECK(rows.records[2].target.empty());
    CHECK(rows.records[2].address == "192.0.2.1");

    CHECK(dns_lookup_prefix("dns  mx\texample.com", "mx", "example.com") == "dns  ");
    CHECK(dns_lookup_prefix("look up mx example.com", "mx", "example.com") == "look up ");
    CHECK_FALSE(dns_lookup_prefix("dns mxexample.com", "mx", "example.com").has_value());
    CHECK_FALSE(dns_lookup_prefix("dns mx example.org", "mx", "example.com").has_value());
}

TEST_CASE("dns: PTR lookups send the reverse name of an IP literal", "[plugins][dns]") {
    std::string name;
    REQUIRE(dns_query_name("192.0.2.1", ARES_REC_TYPE_PTR, &name));
    CHECK(name.starts_with("1.2.0.192.in-addr.arpa"));
    REQUIRE(dns_query_name("2001:db8::1", ARES_REC_TYPE_PTR, &name));
    CHECK(name.starts_with("1.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.8.b.d.0.1.0.0.2.ip6.arpa"));
    REQUIRE(dns_query_name("192.0.2.1", ARES_REC_TYPE_A, &name));
    CHECK(name == "192.0.2.1");
    REQUIRE(dns_query_name("Example.COM.", ARES_REC_TYPE_PTR, &name));
    CHECK(name == "Example.COM.");
}

#if defined(KBD_LAUNCHER_DNS_ICU)
TEST_CASE("dns: internationalized names show in Unicode with the ACE form alongside", "[plugins][dns]") {
    std::string name;
    REQUIRE(dns_query_name(
        "B\xC3\xBC"
        "cher.example.",
        ARES_REC_TYPE_MX, &name));
    CHECK(name == "xn--bcher-kva.example.");
    CHECK_FALSE(dns_query_name(
        "a\xE2\x80\x8D"
        "b.example",
        ARES_REC_TYPE_A, &name)); // ZWJ fails CheckJoiners

    test_response response;
    response.add_mx("xn--bcher-kva.example", 10, "xn--bcher-kva.example");
    response.add_name(
        "www.xn--bcher-kva.example", ARES_REC_TYPE_CNAME, ARES_RR_CNAME_CNAME, "shop.xn--bcher-kva.example");
    response.add_name("x.example", ARES_REC_TYPE_CNAME, ARES_RR_CNAME_CNAME, "xn--a\\.b.example");
    response.add_name("x.example", ARES_REC_TYPE_CNAME, ARES_RR_CNAME_CNAME, "xn--a.example");
    response.add_txt("xn--bcher-kva.example", {"xn--bcher-kva"});

    const dns_rows rows = rows_of(response, ARES_REC_TYPE_MX, "xn--bcher-kva.example");
    REQUIRE(rows.records.size() == 5);

    const dns_record_row &mx = rows.records[0];
    CHECK(
        mx.title == "10 b\xC3\xBC"
                    "cher.example");
    CHECK(mx.ace_title == "10 xn--bcher-kva.example");
    CHECK(mx.subtitle == "10 xn--bcher-kva.example");
    CHECK(mx.zone_line == "xn--bcher-kva.example. 300 IN MX 10 xn--bcher-kva.example.");
    CHECK(
        mx.target == "b\xC3\xBC"
                     "cher.example");

    CHECK(
        rows.records[1].subtitle == "CNAME" +
                                        DOT +
                                        "www.b\xC3\xBC"
                                        "cher.example" +
                                        DOT +
                                        "shop.xn--bcher-kva.example");
    CHECK(rows.records[2].title == "xn--a\\.b.example");
    CHECK(rows.records[3].title == "xn--a.example");
    CHECK(rows.records[4].title == "xn--bcher-kva");
}

TEST_CASE("dns: IDN converts a name to its other form without a lookup", "[plugins][dns]") {
    const test_recorder to_ace = lookup(
        "dns idn B\xC3\xBC"
        "cher.example.",
        "idn",
        "B\xC3\xBC"
        "cher.example.");
    CHECK(to_ace.diagnostics.empty());
    REQUIRE(to_ace.items.size() == 1);
    const result_item &ace = to_ace.items[0];
    CHECK(ace.title == "xn--bcher-kva.example.");
    CHECK(
        ace.subtitle == "B\xC3\xBC"
                        "cher.example.");
    REQUIRE(ace.actions.size() == 1);
    CHECK(ace.actions[0].label == "Copy");
    CHECK(ace.actions[0].kind == action_kind::copy);
    CHECK(ace.actions[0].args == std::vector<std::string>{"xn--bcher-kva.example."});
    CHECK(ace.completion.empty());

    const test_recorder to_unicode = lookup("dns IDN www.xn--bcher-kva.example", "IDN", "www.xn--bcher-kva.example");
    REQUIRE(to_unicode.items.size() == 1);
    CHECK(
        to_unicode.items[0].title == "www.b\xC3\xBC"
                                     "cher.example");
    CHECK(to_unicode.items[0].subtitle == "www.xn--bcher-kva.example");

    const test_recorder unchanged = lookup("dns idn example.com", "idn", "example.com");
    REQUIRE(unchanged.items.size() == 1);
    CHECK(unchanged.items[0].title == "example.com");
    CHECK(unchanged.items[0].subtitle.empty());

    const test_recorder invalid = lookup("dns idn xn--a.example", "idn", "xn--a.example");
    CHECK(invalid.items.empty());
    CHECK(
        invalid.diagnostics == std::vector<std::string>{"xn--a.example is not a valid internationalized domain name"});
}
#else
TEST_CASE("dns: without IDN support, names stay ASCII and IDN is an unknown type", "[plugins][dns]") {
    std::string name;
    CHECK_FALSE(dns_query_name(
        "b\xC3\xBC"
        "cher.example",
        ARES_REC_TYPE_A, &name));
    CHECK(
        lookup("dns idn example.com", "idn", "example.com").diagnostics ==
        std::vector<std::string>{"Unknown record type idn"});

    test_response response;
    response.add_mx("example.com", 10, "xn--bcher-kva.example");
    const dns_record_row row = only_row(response, ARES_REC_TYPE_MX, "example.com");
    CHECK(row.title == "10 xn--bcher-kva.example");
    CHECK(row.ace_title == row.title);
}
#endif
