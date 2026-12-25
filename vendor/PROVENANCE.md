# Reference provenance

- `nlohmann/json.hpp` is the v3.11.3 amalgamated header from
  https://github.com/nlohmann/json/blob/v3.11.3/single_include/nlohmann/json.hpp.
  SHA-256: `9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6`.
  License: MIT, reproduced in `licenses/nlohmann-MIT.txt`.
- XCFG implementation is newly written against the behavior described in the
  CompoundConfig 20210208 Concepts/format documentation and GET examples. It
  does not compile, link, or vendor CompoundConfig, TinyXml, Boost, or Qt.
- `tests/fixtures/configure-*.xcfg` are copies of the supplied configurations
  retained as read-only test inputs.
