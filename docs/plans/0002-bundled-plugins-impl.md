# keyboard-launcher: bundled plugins implementation

Revision 19, 2026-12-14. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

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

- `virConnectOpenAuth` with a null auth argument opens the connection per query and per invoke, closed by a `scope_guard`. `virSetErrorFunc` with a no-op handler in `create` stops libvirt's default printing to stderr, and failures are read from `virGetLastError` on the calling thread.
- `virConnectListAllDomains` lists active and inactive domains in one call. Per domain: `virDomainIsActive`, `virDomainGetState` for the state, `virDomainGetMetadata` with `VIR_DOMAIN_METADATA_TITLE` for the title, `virDomainGetAutostart`, `virDomainGetUUIDString`, and for active domains `virDomainInterfaceAddresses` with `VIR_DOMAIN_INTERFACE_ADDRESSES_SRC_LEASE`.
- Missing title metadata surfaces as `VIR_ERR_NO_DOMAIN_METADATA`, which counts as no title, not as a failure.
- Invokes look the domain up again by name with `virDomainLookupByName` and call `virDomainCreate`, `virDomainShutdown`, `virDomainReboot` with flags 0, or `virDomainDestroy`.
- The five `icon_*` settings go through the shared icon setting helper in `core/str.h` that `pass` introduces.
- Tests cover state grouping and order with equal titles, the title fallback, the subtitle with and without autostart and address, IPv4 preferred over IPv6, and the action set per state, against libvirt's `test:///default` driver.

## pass

- libsecret, as pkg-config module `libsecret-1`, linked dynamically, does all Secret Service work: sessions, collection and item lookup, unlock prompts and secret retrieval. `KBD_LAUNCHER_PLUGIN_PASS` goes through `kbd_launcher_feature_pkg`.
- A Secret Service client written over libdbus-1 or basu was rejected, being large and untested against the prompt and unlock behavior of GNOME Keyring, KeePassXC, KWallet and oo7.
- Only the full API applies, since the simple `secret_password_*` API is bound to the default collection. The plugin opens a non-shared service through `secret_service_open_sync`, finds the collection by label among `secret_service_get_collections` or by path through `secret_collection_new_for_dbus_path_sync`, and reads items through `secret_collection_get_items`, `secret_item_get_label` and `secret_item_get_attributes`.
- The `icon` setting reuses freerdp's reader. Its branch in `read_settings` (`freerdp.cpp`) moves into an inline helper in `core/str.h` next to `str_setting_path`, taking the default name and returning the image string and kind or failure, and freerdp calls it too.
- A query checks `secret_collection_get_locked` before listing. `secret_service_unlock_sync` handles locked collections and items, and `secret_item_load_secret_sync` plus `secret_item_get_secret` retrieves the secret. The bytes from `secret_value_get` go straight into `kbl_host::follow_up`, which copies them, so libsecret's non-pageable `SecretValue` is the plugin's only copy and `secret_value_unref` releases it.
- The public API is made of GLib types (`GError **`, `GCancellable *`, `GList *`, `GHashTable *`, GObject references, `gchar *`), so the plugin calls glib-2.0, gobject-2.0 and gio-2.0 directly. `libsecret-1.pc` lists them under `Requires`, and the single pkg-config import carries their flags.

### Cleanup

- `g_autoptr`, `g_autofree`, `g_auto` and `g_autolist` rely on the GNU `cleanup` attribute, a vendor extension, and are not used. `g_clear_pointer` and `g_clear_object` are avoided as well. Their expansion depends on the compiler and the GLib version, falling back to C-style casts, and the slot guards below already cover them.
- Every owned GLib pointer sits in exactly one local slot, released at scope exit by a `scope_guard` that calls the matching release function when the slot is non-null. The guard is local to the plugin and moves to `core/types.h` once a second module needs it.
- Passing ownership on, such as keeping the service in the instance state, empties the slot with `std::exchange(slot, nullptr)`, which leaves the guard nothing to release. No pointer is released anywhere but in its slot's guard or the instance's `destroy`, which rules out double frees regardless of the allocator's detection.
- Lists from `secret_service_get_collections` and `secret_collection_get_items` own their elements and are released only through `g_list_free_full(list, g_object_unref)`. An element kept past its list takes its own `g_object_ref` first.
- Strings returned with transfer full, such as labels, are released with `g_free`, never `std::free`. Keys and values of the attribute table belong to the table, released with `g_hash_table_unref`, and the bytes of a `SecretValue` belong to it.
- A `GError *` slot must be null before each call that takes it. `g_clear_error`, a plain function, frees and resets it between calls on the same slot.
