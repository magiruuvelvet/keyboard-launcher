# keyboard-launcher: totp plugin implementation

Revision 4, 2026-12-15. Specification: [`0005-totp.md`](0005-totp.md).

## Plugin and tool

- `cmake/`: `libsodium` through `feature_pkg`, `KBD_LAUNCHER_PLUGIN_TOTP` (`AUTO`), linked dynamically
- `src/plugins/totp/totp_sha1.{h,cpp}`: SHA-1 and HMAC-SHA1, since libsodium has no SHA-1
- `src/plugins/totp/totp_otp.{h,cpp}`: truncated value over `totp_sha1` and `crypto_auth_hmacsha256_*`/`crypto_auth_hmacsha512_*` with arbitrary key lengths, decimal and Steam renderings
- `src/plugins/totp/totp_base32.{h,cpp}`, `totp_uri.{h,cpp}` with `steam` type, `encoder` and a forced Steam mode for `--steam`
- Base64 decoding through libsodium's `sodium_base642bin` with `sodium_base64_VARIANT_ORIGINAL_NO_PADDING` after stripping spaces and trailing `=`
- `src/plugins/totp/totp_db.{h,cpp}`: header, payload codec, `crypto_pwhash` (Argon2id), `crypto_aead_xchacha20poly1305_ietf_*`, `sodium_malloc`/`sodium_memzero` for key, passphrase and payload, atomic write
- static library `kbd_launcher_totp_core` from those files, shared by plugin and tool
- `src/plugins/totp/totp.cpp`: plugin, lock deadline thread with a condition variable joined in `destroy`, file identity check per query, `example.yaml` snippet
- `src/tools/totp/main.cpp` and `CMakeLists.txt`: `keyboard-launcher-totp`, termios echo off on `/dev/tty`, `--passphrase-fd`, `fcntl` lock on `<database>.lock`
- `src/tools/totp/totp_icons.{h,cpp}`: lexical normal form and containment check (no existing path normalizer in `src/`), copy into `icons/` through a temporary file and rename, content comparison for reuse, called before the database write
- `totp_db`: refuse `file` images not in normal form, plugin joins them onto the database directory
- top-level `CMakeLists.txt`: `add_subdirectory` for plugin and tool behind the option
- tests: RFC 2202 HMAC-SHA1 vectors, RFC 4226 appendix D, RFC 6238 appendix B for all three algorithms, Steam codes against KeePassXC's test vectors, RFC 4648 section 10 Base32 and Base64, URI accept and refuse cases including both Steam markers and invalid Steam parameters, Steam entry with decimal parameters refused, database round trip, tampered header, tampered payload, non-zero padding, `file` image not in normal form refused, image inside `icons/` kept with normalized path, image outside copied, identical name and content reused, differing content refused
