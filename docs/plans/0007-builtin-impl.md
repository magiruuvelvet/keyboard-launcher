# keyboard-launcher: builtin source implementation

Revision 2, 2026-12-17. Specification: [`0007-builtin.md`](0007-builtin.md).

## Tasks

- Layout: `src/builtins/builtin.{h,cpp}`, `src/builtins/CMakeLists.txt` (`kbd_launcher_builtins`, static) and `src/builtins/example.yaml` replace `src/plugins/builtin/`. `builtin.h` keeps `const privileged_plugin &builtin_plugin()`.
- Builtins: `accept` takes only `builtin`, replacing the `builtin.<id>` values and `builtin_kind`, and gives the texts of 0007 section 5 in `I18N_HOST_DOMAIN`.
- Builtins: `validate` reads `settings_doc`, replacing the refusal of every key and help's prefix-only rule: only `commands`, entries with `command` and optional `alias`, unknown keys, unknown commands, empty aliases and duplicate commands reported with lines, non-`any` triggers on their `match` line.
- Builtins: `create` converts `settings_doc` into the ordered command list with aliases filled from command names. `query` walks it, adds quit and reload on an exact alias match and help's list on a prefix match with the remainder as filter, then pushes once through `instance_push`.
- Builtins: item keys `quit`, `reload` and `help:<instance name>`, which can't collide since instance names exclude `:`.
- Builtins: `example.yaml` with the single instance of 0007 section 6, snippet order stays 1000.
- Build: top-level `add_subdirectory(src/builtins)`, `src/ui/CMakeLists.txt` and `test/CMakeLists.txt` link `kbd_launcher_builtins`, `main.cpp`, `test/test_privileged.h` and `example_config_test.cpp` include `builtins/builtin.h`. Remove `src/plugins/builtin/`.
- Tests: `config_test.cpp` replaces the `builtin.help` prefix-only case with non-`any` triggers, a `builtin.<rest>` value, an unknown command, an unknown entry key, an empty alias, a duplicate command, and absent `commands` accepted.
- Tests: `host_test.cpp` covers an exact quit and reload alias (a query with a trailing space shows nothing), an alias override, item order following `commands`, help listing and filtering after its alias, and the `builtin` entry's own help subtitle.
- Docs: 0001 sections 8.2 (`completion` row and example), 8.4 (instance list bullet) and 9 (replaced by a pointer to 0007).
- Docs: 0002 section 1's reference to 0001 section 9, README `builtin` section, `cmake/example_config.cmake` order comment.
- Progress report: changelog entry once landed.
