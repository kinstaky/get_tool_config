#include "config_diff.h"
#include <functional>
namespace xcfg {
namespace {
std::string join(const std::vector<std::string> &parts, size_t end = std::string::npos) {
    std::string result;
    for (size_t i = 0; i < std::min(end, parts.size()); i++) {
        if (i)
            result += '.';
        result += parts[i];
    }
    return result;
}
bool is_default(const std::string &path) {
    auto parts = split(path);
    return std::any_of(parts.begin(), parts.end(),
                       [](auto &p) { return p.size() > 3 && p.substr(p.size() - 3) == "[*]"; });
}
bool within(const std::string &path, const std::string &scope) {
    return scope.empty() || path == scope || path.rfind(scope + ".", 0) == 0;
}
std::string relative(const Document &doc, const std::string &path) {
    auto p = split(path);
    if (!p.empty() && p.front() == key(doc.root()))
        p.erase(p.begin());
    return join(p);
}
std::string class_name(const std::string &part) {
    return part.substr(0, part.find('['));
}
using Domain = std::map<std::string, std::set<std::string>>;
struct Entry {
    Node node;
    std::string full_path;
    J state;
};
using Entries = std::map<std::string, Entry>;
J state(Node node, bool metadata) {
    J j = {{"value", typed_value(node)}, {"type", value_type(node)}};
    if (metadata) {
        j["unit"] = property(node, "unit");
        j["range"] = property(node, "range");
    }
    return j;
}
Entries collect(const Document &doc, bool metadata, const std::string &scope, Domain &domain) {
    Entries out;
    auto paths = doc.paths(true, false, scope);
    for (auto &path : paths) {
        auto p = relative(doc, path);
        if (p.empty() || !within(p, scope))
            continue;
        bool templ = is_default(p);
        if (templ)
            continue;
        if (!templ) {
            auto parts = split(p);
            for (size_t d = 0; d < parts.size(); d++)
                if (parts[d].find('[') != std::string::npos)
                    domain[join(parts, d) + "|" + class_name(parts[d])].insert(parts[d]);
        }
        Node n = doc.resolve(path);
        if (scalar(n))
            out.emplace(p, Entry{n, path, state(n, metadata)});
    }
    return out;
}
Entries stored_entries(const Document &doc, bool metadata, const std::string &scope,
                       bool templates_only) {
    Entries out;
    for (auto &p : doc.paths(false)) {
        auto rel = relative(doc, p);
        if (rel.empty() || !within(rel, scope) || (templates_only && !is_default(rel)))
            continue;
        auto n = doc.resolve(p);
        if (scalar(n))
            out.emplace(rel, Entry{n, p, state(n, metadata)});
    }
    return out;
}
J origin(const Document &doc, const Entry &e, bool stored) {
    auto r = doc.describe(e.full_path, !stored);
    J out;
    for (auto k :
         {"source_file", "source_line", "source_path", "inherited", "value", "unit", "range"})
        out[k] = r[k];
    return out;
}
J compare(const Document &a, const Document &b, const Entries &left, const Entries &right,
          bool stored) {
    std::set<std::string> paths;
    for (auto &e : left)
        paths.insert(e.first);
    for (auto &e : right)
        paths.insert(e.first);
    J result = J::array();
    for (auto &path : paths) {
        auto l = left.find(path), r = right.find(path);
        if (l != left.end() && r != right.end() && l->second.state == r->second.state)
            continue;
        J change = {{"path", path},
                    {"kind", l == left.end()    ? "added"
                             : r == right.end() ? "removed"
                                                : "changed"},
                    {"before", l == left.end() ? J(nullptr) : l->second.state},
                    {"after", r == right.end() ? J(nullptr) : r->second.state},
                    {"grouped", false},
                    {"count", 1}};
        change["before_source"] = l == left.end() ? J(nullptr) : origin(a, l->second, stored);
        change["after_source"] = r == right.end() ? J(nullptr) : origin(b, r->second, stored);
        result.push_back(change);
    }
    return result;
}
J aggregate(J rows, const Domain &domain) {
    size_t depth = 0;
    for (auto &r : rows)
        depth = std::max(depth, split(r["path"]).size());
    for (size_t d = depth; d-- > 0;) {
        struct Bucket {
            std::vector<size_t> indices;
            std::set<std::string> ids;
            std::string domain_key;
            std::string pattern;
        };
        std::map<std::string, Bucket> buckets;
        for (size_t i = 0; i < rows.size(); i++) {
            auto parts = split(rows[i]["path"]);
            if (d >= parts.size() || parts[d].find('[') == std::string::npos ||
                parts[d] == class_name(parts[d]) + "[*]")
                continue;
            auto domain_key = join(parts, d) + "|" + class_name(parts[d]);
            auto found = domain.find(domain_key);
            if (found == domain.end() || found->second.size() < 2)
                continue;
            auto id = parts[d];
            parts[d] = class_name(id) + "[*]";
            auto pattern = join(parts);
            // The target value/type must agree; old values may differ and remain in members.
            auto signature = pattern + "|" + rows[i]["kind"].dump() + "|" + rows[i]["after"].dump();
            auto &bucket = buckets[signature];
            bucket.indices.push_back(i);
            bucket.ids.insert(id);
            bucket.domain_key = domain_key;
            bucket.pattern = pattern;
        }
        std::set<size_t> consumed;
        J merged = J::array();
        for (auto &[signature, bucket] : buckets) {
            const auto &expected = domain.at(bucket.domain_key);
            if (bucket.ids != expected || bucket.indices.size() != expected.size())
                continue;
            J members = J::array();
            J before = rows[bucket.indices[0]]["before"];
            bool uniform = true;
            for (auto i : bucket.indices) {
                consumed.insert(i);
                const auto &row = rows[i];
                if (row["before"] != before || row.value("before_uniform", true) == false)
                    uniform = false;
                if (row["grouped"].get<bool>())
                    for (auto &m : row["members"])
                        members.push_back(m);
                else
                    members.push_back(row);
            }
            std::sort(members.begin(), members.end(), [](const J &a, const J &b) {
                return a["path"].get<std::string>() < b["path"].get<std::string>();
            });
            merged.push_back({{"path", bucket.pattern},
                              {"kind", rows[bucket.indices[0]]["kind"]},
                              {"before", uniform ? before : J(nullptr)},
                              {"before_uniform", uniform},
                              {"after", rows[bucket.indices[0]]["after"]},
                              {"grouped", true},
                              {"count", members.size()},
                              {"coverage", "all declared siblings within the comparison scope"},
                              {"members", members}});
        }
        for (size_t i = 0; i < rows.size(); i++)
            if (!consumed.count(i))
                merged.push_back(rows[i]);
        rows = merged;
    }
    std::sort(rows.begin(), rows.end(), [](const J &a, const J &b) {
        return a["path"].get<std::string>() < b["path"].get<std::string>();
    });
    return rows;
}
std::string value_text(const J &v) {
    if (v.is_null())
        return "(absent)";
    auto s = v["value"].dump() + " (" + v["type"].get<std::string>() + ")";
    if (v.contains("unit"))
        s += " [unit=" + v["unit"].dump() + ", range=" + v["range"].dump() + "]";
    return s;
}
} // namespace
J diff(const Document &before, const Document &after, const DiffOptions &o) {
    Domain domain;
    auto scope = o.scope;
    if (!scope.empty()) {
        auto parts = split(scope);
        if (parts.front() == key(before.root()) || parts.front() == key(after.root()))
            parts.erase(parts.begin());
        scope = join(parts);
        if (!scope.empty() && is_default(scope) && !o.stored)
            throw Error("Effective diff scope must address concrete instances; use --stored for "
                        "default declarations");
    }
    if (!scope.empty()) {
        bool exists = false;
        for (auto *doc : {&before, &after}) {
            try {
                doc->resolve(scope);
                exists = true;
            } catch (const Error &) {
            }
        }
        if (!exists)
            throw Error("Scope not found in either configuration: " + scope);
    }
    if (!scope.empty()) {
        auto exists = [&](const Document &d) {
            try {
                d.resolve(scope);
                return true;
            } catch (const Error &) {
                return false;
            }
        };
        if (!exists(before) && !exists(after))
            throw Error("Scope does not exist in either configuration: " + scope);
    }
    Entries a, b;
    if (o.stored) {
        a = stored_entries(before, o.metadata, scope, false);
        b = stored_entries(after, o.metadata, scope, false);
    } else {
        a = collect(before, o.metadata, scope, domain);
        b = collect(after, o.metadata, scope, domain);
    }
    auto expanded = compare(before, after, a, b, o.stored);
    J templates = J::array();
    if (!o.stored)
        templates = compare(before, after, stored_entries(before, o.metadata, scope, true),
                            stored_entries(after, o.metadata, scope, true), true);
    auto changes = !o.stored && o.aggregate ? aggregate(expanded, domain) : expanded;
    auto out = envelope();
    out["schema_version"] = 2;
    out["mode"] = o.stored ? "stored" : "effective";
    out["scope"] = scope;
    out["metadata_compared"] = o.metadata;
    out["equivalent"] = expanded.empty();
    out["roots"] = {{"before", key(before.root())}, {"after", key(after.root())}};
    out["before_file"] = before.describe(key(before.root()))["source_file"];
    out["after_file"] = after.describe(key(after.root()))["source_file"];
    out["changed_parameter_count"] = expanded.size();
    out["reported_change_count"] = changes.size();
    out["changes"] = changes;
    out["default_changes"] = templates;
    out["grouping_note"] =
        "A summarized [*] path covers only the concrete member paths listed in members; it does "
        "not assert that a stored wildcard declaration changed.";
    return out;
}
std::string render_diff(const J &r) {
    std::ostringstream out;
    out << "Before: " << r["before_file"].get<std::string>()
        << "\nAfter: " << r["after_file"].get<std::string>() << "\n\n";
    out << "Mode: " << r["mode"].get<std::string>() << "; " << r["changed_parameter_count"]
        << " changed parameters in " << r["reported_change_count"] << " reported changes.\n\n";
    auto section = [&](const J &rows, const std::string &title) {
        if (rows.empty())
            return;
        out << title << ":\n";
        for (auto &row : rows) {
            auto before = row.value("before_uniform", true) ? value_text(row["before"])
                                                            : "mixed (use --expand)";
            out << "  " << row["path"].get<std::string>() << ": " << before << " -> "
                << value_text(row["after"]) << " [" << row["count"] << " path(s)]\n";
        }
        out << '\n';
    };
    section(r["changes"], "Parameter changes");
    section(r["default_changes"], "Stored default changes (separate from concrete effects)");
    if (r["changes"].empty())
        out << "No parameter changes in the selected mode/scope.\n\n";
    out << r["grouping_note"].get<std::string>() << "\n";
    return out.str();
}
} // namespace xcfg
