# get_tool_config

Build `daq-config` with CMake 3.18+, a C++17 compiler and libxml2 development headers. Offline tests require Python 3.

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
(cd build && ctest --output-on-failure)
export PATH="$PWD/build:$PATH"
~~~

See [dependency provenance](vendor/PROVENANCE.md).

## Configuration editing

Always quote paths containing `[*]` or other shell metacharacters.

```sh
build/daq-config find tests/fixtures/configure-pulser.xcfg --query readoutDepth
build/daq-config explain tests/fixtures/configure-pulser.xcfg \
  'Node[CoBo].Instance[0].Module.readoutDepth' --format json
build/daq-config set tests/fixtures/configure-pulser.xcfg \
  'Node[CoBo].Instance[0].Module.readoutDepth' 256 --output candidate.xcfg
build/daq-config diff tests/fixtures/configure-pulser.xcfg candidate.xcfg --effective --format json
build/daq-config apply tests/fixtures/configure-pulser.xcfg --patch examples/edits.json \
  --output candidate-batch.xcfg
```

`get`/`explain` resolve defaults; `--stored` requires a literal declaration.
`list`/`find` use stored declarations unless `--effective` is specified.
`diff` defaults to effective values with sibling grouping; `--stored` compares literal
parameter declarations. See [semantic diff](docs/config-diff.md) for grouping and JSON schema v2.
Output includes source file/line/path, documentation, type, unit, range, and whether
the value is inherited. `[*]` explicitly addresses a default object, not all devices.
A set on an inherited scalar creates a local override; `unset` removes that override.
Missing instances require `--create-instance`; unknown parameter names are rejected.

Changes normally write a new file. `--in-place` creates `FILE.bak` and replaces the
file atomically; it refuses to overwrite an existing backup. `--preview` validates
an edit without writing it. For bulk changes, `--select` takes a full-path regular
expression and requires an explicit set value. Preview its matches first.

For configs with includes, use `--output-bundle NEW_DIRECTORY`. It copies the root
and all relative includes into a self-contained directory, retaining include links.
The result's `root_config` identifies the copied entrypoint. Included files are
never edited in place. An edit to a file included in two locations affects both
locations in the copied bundle, and source provenance makes this visible.
