#pragma once
#include "xcfg.h"
namespace xcfg {
struct DiffOptions {
    bool stored = false;
    bool aggregate = true;
    bool metadata = false;
    std::string scope;
};
// Summarized [*] paths denote exactly the concrete members listed in each change.
// They do not mean that the stored wildcard declaration itself was edited.
J diff(const Document &before, const Document &after, const DiffOptions &options = {});
std::string render_diff(const J &report);
} // namespace xcfg
