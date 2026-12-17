# keyboard-launcher: privileged plugins

Revision 3, 2026-12-17. Base specification: [`0001-initial.md`](0001-initial.md).

> For consideration: a private directory shared by all instances of one privileged plugin, such as a cache for a script runtime. Each instance currently has only its own.

## 1. Scope

- A privileged plugin is compiled into the host. It claims `plugin` values of the configuration and serves their instances without a library and outside the plugin ABI (0001 section 10).
- It exists for sources that need more of the host than the ABI offers, such as the `builtin` source ([`0007-builtin.md`](0007-builtin.md)), or that load plugins by themselves, such as a script runtime.
- It has no ABI version, no descriptor and no host service table. The host build decides which privileged plugins exist.
- Everything not stated here applies as for library plugins: instance list placement, triggers, routing, sections, the item cap, private directories, invoke dispositions, prompts and the trust model of 0001 section 10.8.

## 2. Name claims

- Each privileged plugin claims one or more roots. A root is a non-empty string without `.` or `/`.
- A root covers the `plugin` value equal to it and every value of the form `<root>.<rest>` with a non-empty rest.
- No two privileged plugins of one build claim the same root.
- Claims take precedence over `plugin_paths`. A covered value never loads a library, even when a file of that base name exists.
- For each covered value, the plugin decides at configuration load whether it serves it. A refused value is a configuration error on the instance's `plugin` line, with the plugin's reason. A `<root>.` value with an empty rest is always an error.
- An accepted value yields the name and description that `help` shows for the instance (0007 section 4), and the translation domain of its texts.

## 3. Configuration

- `settings` of an instance with a covered value are a YAML tree under the rules of 0001 section 8.1. Nested mappings and sequences are allowed, and null stays distinct from a quoted `""`. The string and list rule of 0001 section 8.2 doesn't apply. Absent or null settings reach the plugin as a tree whose root is null.
- The plugin validates the instance at configuration load: its triggers and its settings, unknown keys included. Its diagnostics are configuration diagnostics of 0001 section 8.3, with lines, and make the configuration invalid. An invalid reload therefore leaves the running instances untouched.
- The plugin states field paths relative to the instance, such as `settings.x`, and the host prefixes them with the instance's, such as `instances[2].settings.x`. A refused value is reported as `instances[<i>].plugin: <reason>`.
- Validation judges the configuration alone. Failures that depend on anything else, such as a missing script file, belong to `create` and disable the instance as in 0001 section 8.3.
- `create` receives the instance's configuration as validated.

## 4. Lifecycle and threading

- Each instance has one host worker, and the calls `create`, `query`, `visible`, `invoke`, `submit` and `destroy` run on it serially in enqueue order, as in 0001 section 10.4. Their ordering, cancellation and discard rules are those of 0001 sections 10.4 to 10.7.
- A privileged plugin may run threads of its own, including threads shared by several of its instances, such as one virtual machine thread. Host calls from those threads follow the rules of the "any thread" services of 0001 section 10.3.
- Everything an instance started is stopped before its `destroy` returns. A thread shared by several instances stops before the `destroy` of the last of them returns, which leaves nothing running across a reload.

## 5. Host access

- The host services of 0001 section 10.3 are available with the same semantics, called directly instead of through the service table.
- `invoke` and `submit` may ask the host to quit or to reload, with the effect of the IPC command of the same name. The request travels with the invoke result. A later request replaces an earlier one, and requests outside `invoke` and `submit` are discarded and logged.
- Any thread may read the instance catalog: every configured instance in configuration order with its name, title, configured `plugin` value, plugin name, description, translation domain, triggers and failure reason (0007 section 4). The host updates it on each load and on create failures.
- Items, images and actions are handed over in the host's own form. The checks of 0001 sections 10.3 and 10.8 on plugin-supplied data don't apply, and data violating 0001 section 6 is a defect of the plugin under the trust model. Generation, item cap and key uniqueness rules still apply.

## 6. Rejected alternatives

- Exact names only, with a loader choosing its script through settings, was rejected because every loader instance would repeat the loader's name and a settings key for what the `plugin` value can say.
- Separate claim forms for names and namespaces were rejected because a root covering both keeps one lookup, and a plugin that serves no namespace refuses it at configuration load.
- Validating settings in `create` was rejected because an invalid value would only show after a reload had already replaced the instances.
- Calls on the main thread instead of a host worker were rejected because they add a second call path and let a privileged plugin block the window.
- Privileged plugins in shared libraries were rejected because a C++ interface between separately compiled binaries has no stable ABI, which is what the plugin ABI exists for.
