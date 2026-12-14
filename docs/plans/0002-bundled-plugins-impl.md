# keyboard-launcher: bundled plugins implementation

Revision 22, 2026-12-14. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

- Each plugin is a `MODULE` library under `src/plugins/<name>`.
- Each plugin adds an `example.yaml` instance snippet and registers it with `kbd_launcher_example_snippet` at the rank listed in `cmake/example_config.cmake`.

## dns

- c-ares 1.28 or later, as pkg-config module `libcares`, keeps the plugin a `MODULE` and leaves wire format parsing to the library. `KBD_LAUNCHER_PLUGIN_DNS` goes through `kbd_launcher_feature_pkg`.
- `ares_query_dnsrec` takes every listed type, reads `resolv.conf`, appends no search domains and never consults the hosts file. `ares_dns_addr_to_ptr` builds the `PTR` reverse name.
- A loop over `ares_process_fds` on the instance worker checks `is canceled` between bounded waits and calls `ares_cancel` on cancellation or at the `timeout_ms` deadline. c-ares' own timeout and tries options stay below that deadline.
- The parsed response carries the rcode, and each RR its owner, TTL and typed fields. TXT strings come from `ares_dns_rr_get_abin`, unknown types arrive as `ARES_REC_TYPE_RAW_RR` with `ARES_RR_RAW_RR_DATA`.
- `ares_dns_rcode_tostr` and `ares_dns_rec_type_tostr` return `UNKNOWN` for unlisted values, which the plugin replaces with `RCODE<n>` and `TYPE<n>`.
- c-ares has no public IDNA API. Its internal UTS #46 codec only converts search domains from the system configuration. IDN therefore uses ICU's `uidna_openUTS46` with `UIDNA_NONTRANSITIONAL_TO_ASCII | UIDNA_NONTRANSITIONAL_TO_UNICODE | UIDNA_CHECK_BIDI | UIDNA_CHECK_CONTEXTJ`, through `uidna_nameToASCII_UTF8` and `uidna_nameToUnicode_UTF8`. A conversion counts as failed when `UIDNAInfo.errors` is non-zero.
- `KBD_LAUNCHER_DNS_ICU` gates IDN support like `KBD_LAUNCHER_MPV_ICU`, with `#if` around every ICU call.
- `icon` goes through `str_setting_image` from `src/core/str.h`, as in `freerdp` and `pass`.
- One record formatter with a clean and a zone mode, sharing the field order, the name escapes and the `\DDD` rule. The title and the zone line both come from it.
- One helper splits the lookup query into the text before the type and the domain span, used for both follow-up actions. A query that doesn't split leaves the follow-up actions out.
- `QDnsLookup` lacks `SOA` and `CAA`, needs an event loop on the worker and would force a `STATIC` plugin. ldns blocks without cancellation and pulls in OpenSSL. libresolv differs across glibc, musl and the BSDs and has neither a per-call deadline nor cancellation.
