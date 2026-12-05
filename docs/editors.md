# Editor documentation and checks

## Ordinary build inputs

Run `make build` for Core C/C++ work. An initial build
is required before the editor can resolve generated and dependency headers.
There is no separate editor SDK or compilation-database bootstrap.

The checked-in `.clangd` uses these ordinary databases:

| Files | Compilation database |
| --- | --- |
| Core implementation, public C headers, examples and C/C++ consumers | `build/debug/compile_commands.json` |
| Optional parser harnesses under `tests/fuzz/` | `build/release/fuzz/compile_commands.json` |

The checked-in configuration selects the default GNU Debug target. For another
`TARGET` or `CONFIG`, build that selection and set `CompilationDatabase` in the
first `.clangd` section to its build directory. For example,
`make build TARGET=arm64-apple-darwin CONFIG=debug` produces
`build/arm64-apple-darwin/debug/compile_commands.json`. Use that directory for
native macOS editing; a GNU database supplies different defines and system
headers. The optional fuzz profile is GNU x86_64 Linux only.

New implementation/consumer files need to belong to a CMake target; refresh the
normal build after adding them. Files absent from the database use inferred
commands, which may have unrelated target flags. Headers inherit the context of
their including sources. Live consumer checks should use declared source files.

The last database comes from `make fuzz-build`; it is needed only when editing
those harnesses. Full clean removes all databases and generated prerequisites;
repeat the corresponding normal build to restore them. Keep `.clangd` aligned
with the producer paths when changing the build layout.

## C and C++ comments

Public declarations use ordinary C89 block comments (`/* ... */`) immediately
above the declaration. The checked-in `.clangd` enables parsing ordinary
comments for hover and completion. Keep ownership, callback thread and
lifetime, units, defaults, partial progress, and return values on the relevant
function, type or field.

Check hover on a free function, receiver method, callback field, configuration
field, enum value and opaque typedef. For example, inspect
`knurl_owned_bytes_init`, `knurl_auth.close`, `knurl_auth_json.prune`,
`knurl_server_callbacks.on_parent_ready`, `knurl_xml_config.max_depth`,
`KNURL_AGAIN` and `knurl_xml_node`. Native-task hovers should cover
`knurl_task_pool_new`, `knurl_task_pool_config.max_tasks`,
`knurl_task_config.timeout_disabled` and `knurl_task_pool.submit`, including
pool limits and retirement ownership. Completion should show the same contract
after `completionItem/resolve` when clangd returns lazy items.

Parser/configuration checks can be reproduced from the checkout root:

```sh
make build
clangd --check=src/xml_mapping.c --tweaks=none
clangd --check=include/knurl/knurl.h --tweaks=none
```

These commands use ordinary `.clangd` discovery. The `--check` exit status alone
does not establish that hover/completion contains comments; that requires real
`textDocument/hover` and `textDocument/completion` LSP requests or inspection in
an editor. The [verification record](https://github.com/c89systems/libknurl/blob/trunk/docs/verification.md) reports those separately.
`--tweaks=none` avoids the previously recorded clangd code-action self-test
limitations; it does not disable parser diagnostics or the live LSP checks.

For the codec and embedding interfaces, check that `knurl_json_schema_from_map`
describes the borrowed map and the NULL runtime case. In the same translation
unit, check `request->json_into` for ownership of partial records, and
`knurl_lua_source_at` for the index, lifetime and byte-view contract.

Archived Lua annotations are reference material for future Luthrum integration;
they have no active editor build or installation contract.
