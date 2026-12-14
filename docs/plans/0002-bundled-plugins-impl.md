# keyboard-launcher: bundled plugins implementation

Revision 20, 2026-12-14. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

- Each plugin is a `MODULE` library under `src/plugins/<name>`.
- Each plugin adds an `example.yaml` instance snippet and registers it with `kbd_launcher_example_snippet` at the rank listed in `cmake/example_config.cmake`.
- `KBD_LAUNCHER_PLUGIN_VIRSH` takes `AUTO` (default), `ON` or `OFF` through `kbd_launcher_feature_pkg` from `cmake/feature_pkg.cmake`, like `KBD_LAUNCHER_PLUGIN_UNICODE`, with libvirt as the pkg-config module.

## dns

The specification section is still a draft. c-ares is the candidate library until it gets its revision.

- c-ares 1.28 or later, as pkg-config module `libcares`, keeps the plugin a `MODULE` and leaves wire format parsing to the library. `KBD_LAUNCHER_PLUGIN_DNS` goes through `kbd_launcher_feature_pkg`.
- `ares_query_dnsrec` takes every listed type, reads `resolv.conf` and never consults the hosts file. `ares_dns_addr_to_ptr` builds the `PTR` reverse name.
- The parsed response carries the rcode, and each RR its owner, TTL and typed fields. TXT strings come from `ares_dns_rr_get_abin` and are joined unquoted. The plugin formats the presentation text per type.
- A loop over `ares_process_fds` on the instance worker checks for cancellation between waits and calls `ares_cancel` on cancellation or at the `timeout_ms` deadline.
- `QDnsLookup` lacks `SOA` and `CAA`, needs an event loop on the worker and would force a `STATIC` plugin. ldns blocks without cancellation and pulls in OpenSSL. libresolv differs across glibc, musl and the BSDs and has neither a per-call deadline nor cancellation.

## virsh

- `virConnectOpenAuth` with a null auth argument opens the connection per query and per invoke, closed by a `scope_guard`, which moves out of `pass.cpp` into `core/types.h`. `virSetErrorFunc` with a no-op handler in `create` stops libvirt's default printing to stderr, and failures are read from `virGetLastError` on the calling thread.
- `virConnectListAllDomains` lists active and inactive domains in one call. Per domain: `virDomainIsActive`, `virDomainGetState` for the state, `virDomainGetMetadata` with `VIR_DOMAIN_METADATA_TITLE` for the title, `virDomainGetAutostart`, `virDomainGetUUIDString`, and for active domains `virDomainInterfaceAddresses` with `VIR_DOMAIN_INTERFACE_ADDRESSES_SRC_LEASE`.
- Missing title metadata surfaces as `VIR_ERR_NO_DOMAIN_METADATA`, which counts as no title, not as a failure.
- Invokes look the domain up again by name with `virDomainLookupByName` and call `virDomainCreate`, `virDomainShutdown`, `virDomainReboot` with flags 0, or `virDomainDestroy`.
- The five `icon_*` settings go through `str_setting_image` in `core/str.h`.
- Tests cover state grouping and order with equal titles, the title fallback, the subtitle with and without autostart and address, IPv4 preferred over IPv6, and the action set per state, against libvirt's `test:///default` driver.
