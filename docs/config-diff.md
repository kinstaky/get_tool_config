# Comparing XCFG parameters

`daq-config diff before.xcfg after.xcfg` compares effective typed parameter values
after resolving includes, wildcard defaults, and explicit overrides. It ignores
comments, whitespace, declaration order, and source-file location. It does not
assume that every theoretically possible instance exists.

```sh
daq-config diff before.xcfg after.xcfg
daq-config diff before.xcfg after.xcfg --scope 'Node[CoBo].Instance[0]' --format text
daq-config diff before.xcfg after.xcfg --expand --format json
daq-config diff before.xcfg after.xcfg --stored --metadata --format json
```

## Grouped changes

If four declared AsAds independently change parameter `A` to the same target value,
the report summarizes the effective changes as:

```text
Node[CoBo].Instance[0].AsAd[*].A: 10 (int) -> 20 (int) [4 path(s)]
```

This works even if the stored `AsAd[*].A` declaration never changed. If the four old
values differ, the summary says “mixed”; JSON `members` and `--expand` retain each
old value. Grouping also works through nested AGET/channel indices.

A wildcard summary is used only if **every declared sibling in the union of the
two configurations, within the selected scope**, has the same kind of change to
the same target value/type. An unchanged sibling, different target value, or mixed
add/change/remove kinds prevents grouping at that level. Noncontiguous and named
IDs are supported; `members` is the exact coverage, not an implied numeric range.
Singletons remain explicit. Grouping does not infer hardware population or ignore
inactive instances; use `--scope` and inspect active flags when interpreting tests.

There are two different meanings of `[*]` in these reports:

- In `changes`, a grouped path summarizes concrete instances; it is not a patch path.
- In `default_changes`, the path identifies a stored wildcard/default declaration.

A default edit whose effective values are protected by explicit overrides is still
listed in `default_changes`. A representation-only edit that leaves all effective
parameters unchanged does not appear in `changes`; use `--stored` to inspect literal
parameter declarations. Declaring/removing entirely empty objects with no effective
scalar parameters is not itself a parameter difference.

## Comparison options

| Option | Meaning |
| --- | --- |
| Default / `--effective` | Compare effective values and types; summarize complete sibling groups |
| `--expand` | Emit each concrete parameter change without grouping |
| `--stored` | Compare literal parameter declarations, including defaults; do not aggregate |
| `--metadata` | Also compare unit and range declarations; metadata is otherwise provenance only |
| `--scope PATH` | Compare one concrete subtree; root prefix is optional |
| `--format text` | Write a readable comparison with source filenames and grouped parameter changes |
| `--format json` | Write schema-v2 structured results with exact grouped members and source provenance |

Numeric formatting such as `1.0` versus `1.00` is ignored. A type change such as int
to real is reported. Unit/range changes can be included explicitly with `--metadata`;
this avoids treating metadata omitted on a new instance override as a hardware-value
change by default. Comparison proves configuration intent, not that ECC programmed
those values or that the hardware responded as intended.

The tool supports only readable text and JSON. Agents can use the JSON to write
Markdown summaries; report formatting is separate from comparison behavior.

## JSON schema v2

The diff output changed from the initial JSON-patch representation to a semantic
report. Other tool result schemas remain version 1. Schema-v2 fields include:

- `mode`, `scope`, `metadata_compared`, `before_file`, `after_file`, and root names.
- `equivalent`: no scalar parameter differences in the selected mode/scope.
- `changed_parameter_count`: number of expanded parameter differences.
- `reported_change_count`: number of rows after optional grouping.
- `changes`: `path`, `kind`, `before`, `after`, `grouped`, and `count`.
- Group rows additionally contain `before_uniform`, `coverage`, and concrete `members`.
- Leaf changes carry `before_source`/`after_source`, including source file, line,
  declaration path, stored text, metadata, and inherited status.
- `default_changes`: stored wildcard declaration changes, separate from concrete effects.

`before`/`after` contain typed `value` and `type`, plus metadata if requested; null
means an absent side. For a group with differing old values, `before` is null and
`before_uniform` is false; read its `members` to distinguish the old values.
`members` always contains concrete leaf changes, including for nested groups.
Grouped summaries are for review and must not be passed directly to `apply`.
