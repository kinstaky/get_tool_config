# Creating an optional integer scalar

Some GET firmware reads optional integer parameters that are absent from the supplied
XCFG, for example `Node[CoBo].Instance[0].Module.triggerPeriod_10ns`. A normal `set`
still rejects an unknown leaf. An explicit opt-in creates one typed scalar declaration
under an existing, concrete object:

```sh
build/daq-config set configure-white.xcfg \
  'Node[CoBo].Instance[0].Module.triggerPeriod_10ns' 25 \
  --create-scalar --type int --unit 10ns --output candidate.xcfg
```

`--create-scalar` is limited to a single-path `set` and requires `--type int`. It only
creates an absent leaf whose parent path is already an explicit object in the loaded
configuration. It does not create parent/instance objects, overwrite an existing scalar
or object, or change an existing scalar's type. An optional `--unit` is written as the
`unit` attribute; no other metadata is accepted. The value is checked by the normal
integer validation, so non-integer text, unsupported types, missing parents, and
collisions fail without writing the output.

The saved declaration reloads as `type="int"` with the supplied unit, and `get` returns
an integer `typed_value`. An effective `diff` against the original reports exactly the
new scalar as an added value; use `--metadata` if the unit declaration also matters.
