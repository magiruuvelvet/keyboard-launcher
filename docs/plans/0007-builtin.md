# keyboard-launcher: builtin source

Revision 2, 2026-12-17. Base specifications: [`0001-initial.md`](0001-initial.md), [`0006-privileged-plugins.md`](0006-privileged-plugins.md). This document replaces 0001 section 9.

## 1. Scope

- `builtin` is a privileged plugin (0006) that offers the commands `help`, `quit` and `reload`. Its settings decide which of them are enabled, in which order, and which query triggers each one.
- It claims the root `builtin` and serves only the bare value. Every `builtin.<rest>` value is refused at configuration load.
- Any number of `builtin` instances may be configured. Each one is independent.

## 2. Configuration

| Key | Type | Default | Meaning |
|---|---|---|---|
| `settings.commands` | list | empty | Enabled commands in order. |
| `settings.commands[].command` | `help`, `quit` or `reload` | required | The command. |
| `settings.commands[].alias` | string | `command` | Query that triggers the command (section 3). |

- A `builtin` instance accepts only `any` triggers. Any other match type is a configuration error on the trigger's `match` line.
- `commands` is the only settings key, and each entry is a mapping with no keys besides `command` and `alias`.
- `alias` is a non-empty string. Two entries may share an alias.
- A command listed twice is an error on the later entry's line.
- An absent, null or empty `commands` enables no command. The instance still loads and never shows an item.

Example:

```yaml
  - name: "builtin"
    title: "keyboard-launcher"
    plugin: "builtin"
    triggers:
      - match: "any"
    settings:
      commands:
        - command: "help"
          alias: "?"
        - command: "quit"
        - command: "reload"
```

## 3. Matching

- Every query reaches the instance through its `any` trigger, and the instance matches it against the aliases itself. Bytes compare exactly, without case folding or trimming.
- `quit` and `reload` match when the query equals the alias, length included.
- `help` matches when the query starts with its alias. The rest of the query is its filter (section 4).
- Matching commands contribute their items in `commands` order. The items of `help` form one block at its position.

## 4. Commands

| Command | Item | Default action |
|---|---|---|
| `quit` | "Quit keyboard-launcher" | Terminate host, same as IPC `quit`. |
| `reload` | "Reload keyboard-launcher" | Hide window, then reload, same as IPC `reload` (0001 section 8.3). Diagnostics become host diagnostics (0001 section 7.6). |
| `help` | One per configured instance | `set_query` to the instance's help completion. Without one, copy the instance name. |

- An instance's help completion comes from its first trigger, in declared order, that offers one: a `prefix` trigger offers its pattern, a `regex` trigger its `completion` (0001 section 8.2). A `builtin` instance has none.
- Every `help` item has the actions "Use prefix" (`set_query` to the instance's help completion), when the instance has one, "Copy instance name" (`copy` of the instance's `name`) and "Copy plugin name" (`copy` of the instance's configured `plugin` value), in this order.
- `help` lists every configured instance in configuration order, including its own and disabled instances. The title is the instance title. The subtitle holds the plugin name, its description and the instance's triggers, with a disabled instance's failure reason in place of the description. Empty parts are left out and the rest are joined by ` · `.
- The plugin name is the descriptor's name or the name a privileged plugin gives (0006 section 2). Without either, or when it is empty, the configured `plugin` value takes its place.
- Triggers are shown as `any`, the literal prefix pattern, or `/pattern/` for `regex`, joined by `, `.
- The completion is the instance's help completion, or none.
- `help` matches its filter against instance name, title and plugin name under the rule of the `filter match` service (0001 section 10.3). A filter without terms lists every instance.

## 5. Texts

- The plugin name is "Builtin" and the description "Builtin host commands". The description covers the source as a whole, independent of the enabled commands.
- Item texts, the name and the description translate within the host's domain ([`0003-i18n.md`](0003-i18n.md) section 3).

## 6. Example configuration

The example configuration (0001 section 8.4) ends with a single `builtin` instance as in section 2: name `builtin`, title `keyboard-launcher`, one `any` trigger, and the commands `help` with the alias `?`, `quit` and `reload`.

## 7. Rejected alternatives

- One instance per command (`builtin.<id>`) was rejected because each command needed its own instance, section and trigger, and their order followed the instance list.
- `prefix` and `regex` triggers on `builtin` were rejected because one trigger can't tell which of several commands a query is for. Aliases do that routing.
- Exact matching for `help` was rejected because it would drop filtering the list.
- `settings` as the sequence itself was rejected because it leaves no room for further `builtin` settings.
