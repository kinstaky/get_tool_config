#include "xcfg.h"
#include <functional>
#include <regex>
namespace xcfg {
std::string trim(std::string s) {
    auto b = s.find_first_not_of(" \t\r\n");
    return b == s.npos ? "" : s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}
std::string property(Node n, const char *name) {
    auto p = xmlGetProp(n, BAD_CAST name);
    std::string s = p ? (char *)p : "";
    xmlFree(p);
    return s;
}
std::string key(Node n) {
    auto id = property(n, "id");
    return std::string((char *)n->name) + (id.empty() ? "" : "[" + id + "]");
}
std::string content(Node n) {
    auto p = xmlNodeGetContent(n);
    std::string s = p ? (char *)p : "";
    xmlFree(p);
    return trim(s);
}
std::vector<Node> children(Node n) {
    std::vector<Node> out;
    for (auto p = n->children; p; p = p->next)
        if (p->type == XML_ELEMENT_NODE)
            out.push_back(p);
    return out;
}
bool scalar(Node n) {
    if (xmlHasProp(n, BAD_CAST "type"))
        return true;
    for (auto p = n->children; p; p = p->next)
        if ((p->type == XML_TEXT_NODE || p->type == XML_CDATA_SECTION_NODE) &&
            !trim((char *)p->content).empty())
            return true;
    return false;
}
std::vector<std::string> split(const std::string &path) {
    std::vector<std::string> result;
    std::string item;
    int bracket = 0;
    for (char c : path) {
        if (c == '[') {
            if (bracket++)
                throw Error("Nested brackets in path");
        }
        if (c == ']') {
            if (--bracket < 0)
                throw Error("Unmatched bracket in path");
        }
        if (c == '.' && !bracket) {
            if (item.empty())
                throw Error("Empty path component");
            result.push_back(item);
            item.clear();
        } else
            item += c;
    }
    if (bracket || item.empty())
        throw Error("Invalid path: " + path);
    result.push_back(item);
    static const std::regex valid("[A-Za-z_][A-Za-z_0-9:-]*(\\[[^\\[\\]]+\\])?");
    for (auto &s : result)
        if (!std::regex_match(s, valid))
            throw Error("Invalid path component: " + s);
    return result;
}
std::string name(const std::string &k) {
    return k.substr(0, k.find('['));
}
std::string default_key(const std::string &k) {
    return name(k) + "[*]";
}
Document::Document(const fs::path &path) {
    xmlInitParser();
    tree_ = load(path);
    if (scalar(root()))
        throw Error("XCFG root must be an object");
}
Tree Document::load(const fs::path &path) {
    auto p = fs::canonical(path);
    if (std::find(stack_.begin(), stack_.end(), p) != stack_.end())
        throw Error("Include cycle: " + p.string());
    stack_.push_back(p);
    auto id = p.string();
    if (!files_.count(id)) {
        auto f = std::make_unique<File>();
        f->path = p;
        f->doc.reset(xmlReadFile(p.c_str(), nullptr, XML_PARSE_NONET | XML_PARSE_BIG_LINES));
        if (!f->doc)
            throw Error("Invalid XML: " + id);
        if (f->doc->intSubset || f->doc->extSubset)
            throw Error("DTD declarations are not supported");
        files_[id] = std::move(f);
    }
    auto r = xmlDocGetRootElement(files_.at(id)->doc.get());
    if (!r)
        throw Error("Empty XML: " + id);
    auto result = build(r, p);
    stack_.pop_back();
    return result;
}
Tree Document::build(Node n, const fs::path &path) {
    origins_[n] = path;
    Tree out{n, {}};
    bool is_scalar = scalar(n);
    auto kids = children(n);
    if (is_scalar && !kids.empty())
        throw Error("Mixed scalar/object content: " + key(n));
    for (auto a = n->properties; a; a = a->next) {
        std::string k = (char *)a->name;
        std::set<std::string> allowed = is_scalar
                                            ? std::set<std::string>{"id", "type", "unit", "range"}
                                            : std::set<std::string>{"id", "include"};
        if (!allowed.count(k))
            throw Error("Unsupported XCFG attribute: " + k + " on " + key(n));
    }
    auto include = property(n, "include");
    if (!include.empty()) {
        if (include.find("://") != std::string::npos || fs::path(include).is_absolute())
            throw Error("Includes must be relative file paths: " + include);
        auto imported = load(path.parent_path() / include);
        out.kids = imported.kids;
    }
    for (auto c : kids)
        out.kids.push_back(build(c, path));
    std::set<std::string> seen;
    for (auto &c : out.kids)
        if (!seen.insert(key(c.node)).second)
            throw Error("Duplicate child: " + key(c.node));
    if (is_scalar)
        validate_value(n, content(n));
    return out;
}
Node Document::resolve_impl(const std::vector<std::string> &path) const {
    // Exact instances establish existence before wildcard fallback is permitted.
    // The deepest proven instance is retained while backtracking, as in GET's Search.
    int proven = -1;
    std::function<Node(const Tree &, size_t)> search = [&](const Tree &t, size_t depth) -> Node {
        if (depth == path.size())
            return t.node;
        auto exact = std::find_if(t.kids.begin(), t.kids.end(),
                                  [&](const Tree &c) { return key(c.node) == path[depth]; });
        if (exact != t.kids.end()) {
            proven = std::max(proven, int(depth));
            if (auto found = search(*exact, depth + 1))
                return found;
        }
        if (path[depth] != default_key(path[depth]) && int(depth) <= proven) {
            auto fallback = std::find_if(t.kids.begin(), t.kids.end(), [&](const Tree &c) {
                return key(c.node) == default_key(path[depth]);
            });
            if (fallback != t.kids.end())
                if (auto found = search(*fallback, depth + 1))
                    return found;
        }
        return nullptr;
    };
    return search(tree_, 0);
}
Node Document::resolve(const std::string &path) const {
    auto p = split(path);
    if (p.front() == key(root()))
        p.erase(p.begin());
    auto n = resolve_impl(p);
    if (!n)
        throw Error("Parameter/instance not found: " + path);
    return n;
}
Tree *Document::explicit_tree(const std::vector<std::string> &path) {
    Tree *t = &tree_;
    for (auto &k : path) {
        auto it = std::find_if(t->kids.begin(), t->kids.end(),
                               [&](const Tree &c) { return key(c.node) == k; });
        if (it == t->kids.end())
            return nullptr;
        t = &*it;
    }
    return t;
}
std::vector<std::string> Document::paths(bool effective, bool include_defaults,
                                         const std::string &scope) const {
    std::vector<std::string> result;
    if (!effective) {
        std::function<void(const Tree &, std::string)> walk = [&](const Tree &t, std::string p) {
            result.push_back(p);
            for (auto &c : t.kids)
                walk(c, p + "." + key(c.node));
        };
        walk(tree_, key(root()));
        return result;
    }
    std::function<void(std::string, std::vector<std::string>)> walk =
        [&](std::string path, std::vector<std::string> relative) {
            result.push_back(path);
            Node n = resolve_impl(relative);
            if (!n || scalar(n))
                return;
            std::set<std::string> candidates;
            std::function<void(const Tree &, size_t)> gather = [&](const Tree &t, size_t i) {
                if (i == relative.size()) {
                    for (auto &c : t.kids)
                        candidates.insert(key(c.node));
                    return;
                }
                for (auto &c : t.kids)
                    if (key(c.node) == relative[i] || key(c.node) == default_key(relative[i]))
                        gather(c, i + 1);
            };
            gather(tree_, 0);
            for (auto &k : candidates) {
                if (!include_defaults && k == default_key(k))
                    continue;
                auto p = relative;
                p.push_back(k);
                if (resolve_impl(p))
                    walk(path + "." + k, p);
            }
        };
    auto start = scope.empty() ? std::vector<std::string>{} : split(scope);
    if (!start.empty() && start.front() == key(root()))
        start.erase(start.begin());
    if (resolve_impl(start)) {
        std::string path = key(root());
        for (auto &part : start)
            path += "." + part;
        walk(path, start);
    }
    return result;
}
std::string value_type(Node n) {
    auto type = property(n, "type");
    if (!type.empty())
        return type;
    auto s = content(n);
    static const std::regex integer_pattern("[+-]?[0-9]+");
    if (std::regex_match(s, integer_pattern))
        return "int";
    static const std::regex hex_pattern("0x[0-9a-fA-F]+");
    if (std::regex_match(s, hex_pattern))
        return "hex";
    try {
        number(s);
        return "real";
    } catch (...) {
    }
    auto lower = s;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    if (lower == "true" || lower == "false")
        return "bool";
    return "string";
}
J parse_value(const std::string &s, const std::string &type) {
    if (type == "string")
        return s;
    if (type == "bool") {
        auto l = s;
        std::transform(l.begin(), l.end(), l.begin(),
                       [](unsigned char c) { return char(std::tolower(c)); });
        if (l != "true" && l != "false")
            throw Error("Expected bool: " + s);
        return l == "true";
    }
    if (type == "real")
        return number(s);
    if (type == "int")
        return integer(s);
    if (type == "hex") {
        static const std::regex hex_pattern("(?:0x)?[0-9a-fA-F]+");
        if (!std::regex_match(s, hex_pattern))
            throw Error("Expected hex: " + s);
        size_t used;
        return std::stoull(s, &used, 16);
    }
    throw Error("Unknown XCFG type: " + type);
}
J typed_value(Node n) {
    return parse_value(content(n), value_type(n));
}
std::vector<std::string> comma_split(const std::string &s) {
    std::vector<std::string> out;
    bool quoted = false, escape = false;
    std::string item;
    for (char c : s) {
        if (c == '"' && !escape)
            quoted = !quoted;
        if (c == ',' && !quoted) {
            out.push_back(trim(item));
            item.clear();
        } else
            item += c;
        escape = c == '\\' && !escape;
    }
    if (quoted)
        throw Error("Unclosed quoted range value");
    out.push_back(trim(item));
    return out;
}
J range_value(std::string s) {
    s = trim(s);
    if (s.size() > 1 && s.front() == '"' && s.back() == '"')
        return J::parse(s);
    if (s == "true" || s == "false")
        return s == "true";
    try {
        if (s.find("0x") == 0)
            return parse_value(s, "hex");
        static const std::regex integer_pattern("[+-]?[0-9]+");
        if (std::regex_match(s, integer_pattern))
            return parse_value(s, "int");
        return parse_value(s, "real");
    } catch (...) {
    }
    return s;
}
void validate_value(Node n, const std::string &s) {
    auto value = parse_value(s, value_type(n));
    auto range = property(n, "range");
    if (range.empty())
        return;
    if (range.size() < 2)
        throw Error("Malformed range: " + range);
    auto terms = comma_split(range.substr(1, range.size() - 2));
    if (range.front() == '{' && range.back() == '}') {
        for (auto &term : terms)
            if (range_value(term) == value)
                return;
        throw Error("Value outside enumeration: " + s + " " + range);
    }
    if ((range.front() == '[' || range.front() == ']') &&
        (range.back() == ']' || range.back() == '[') && terms.size() == 2) {
        auto cmp = [&](const std::string &t, bool lower) {
            if (t == "-inf" && lower)
                return true;
            if ((t == "+inf" || t == "inf") && !lower)
                return true;
            J b = range_value(t);
            if (b.type() != value.type() && !(b.is_number() && value.is_number()))
                throw Error("Range/value type mismatch");
            return lower ? (range.front() == '[' ? value >= b : value > b)
                         : (range.back() == ']' ? value <= b : value < b);
        };
        if (cmp(terms[0], true) && cmp(terms[1], false))
            return;
        throw Error("Value outside interval: " + s + " " + range);
    }
    throw Error("Unsupported range syntax: " + range);
}
J Document::describe(const std::string &path, bool effective) const {
    auto ps = split(path);
    if (ps.front() == key(root()))
        ps.erase(ps.begin());
    Node n = nullptr;
    if (effective)
        n = resolve_impl(ps);
    else {
        auto self = const_cast<Document *>(this);
        auto t = self->explicit_tree(ps);
        if (t)
            n = t->node;
    }
    if (!n)
        throw Error("Unknown path: " + path);
    auto out = J{{"path", path},
                 {"kind", scalar(n) ? "scalar" : "object"},
                 {"source_file", origins_.at(n).string()},
                 {"source_line", xmlGetLineNo(n)}};
    std::string source;
    for (Node p = n; p && p->type == XML_ELEMENT_NODE; p = p->parent)
        source = key(p) + (source.empty() ? "" : "." + source);
    out["source_path"] = source;
    auto explicit_node = const_cast<Document *>(this)->explicit_tree(ps);
    out["inherited"] = !explicit_node || explicit_node->node != n;
    if (scalar(n)) {
        out["value"] = content(n);
        out["typed_value"] = parse_value(content(n), value_type(n));
        out["type"] = value_type(n);
        out["unit"] = property(n, "unit");
        out["range"] = property(n, "range");
    }
    std::string comment;
    for (Node p = n->prev; p && (p->type == XML_TEXT_NODE || p->type == XML_COMMENT_NODE);
         p = p->prev)
        if (p->type == XML_COMMENT_NODE)
            comment = trim((char *)p->content) + " " + comment;
    out["documentation"] = trim(comment);
    return out;
}
void Document::edit(const std::string &path, const J &value, bool create,
                    const std::string &scalar_type, const std::string &scalar_unit) {
    auto ps = split(path);
    if (ps.front() == key(root()))
        ps.erase(ps.begin());
    if (ps.empty())
        throw Error("Cannot edit root");
    Node target = resolve_impl(ps);
    if (!scalar_type.empty()) {
        // Explicit opt-in for an absent leaf only; never materialize parent objects.
        if (target)
            throw Error("--create-scalar requires an absent leaf: " + path);
        auto prefix = std::vector<std::string>(ps.begin(), ps.end() - 1);
        Tree *parent = explicit_tree(prefix);
        if (!parent)
            throw Error("Parent object not found or not concrete: " + path);
        if (scalar(parent->node))
            throw Error("Parent is not an object: " + path);
        auto leaf = ps.back();
        if (std::any_of(parent->kids.begin(), parent->kids.end(),
                        [&](const Tree &c) { return key(c.node) == leaf; }))
            throw Error("Path already exists: " + path);
        Node nn = xmlNewChild(parent->node, nullptr, BAD_CAST name(leaf).c_str(), nullptr);
        auto b = leaf.find('[');
        if (b != std::string::npos)
            xmlSetProp(nn, BAD_CAST "id", BAD_CAST leaf.substr(b + 1, leaf.size() - b - 2).c_str());
        xmlSetProp(nn, BAD_CAST "type", BAD_CAST scalar_type.c_str());
        if (!scalar_unit.empty())
            xmlSetProp(nn, BAD_CAST "unit", BAD_CAST scalar_unit.c_str());
        origins_[nn] = origins_.at(parent->node);
        parent->kids.push_back({nn, {}});
        target = nn;
    }
    if (!target && create) { // Declare concrete instances from a known default object only.
        Tree *t = &tree_;
        std::vector<std::string> prefix;
        for (size_t i = 0; i + 1 < ps.size(); i++) {
            prefix.push_back(ps[i]);
            auto e = explicit_tree(prefix);
            if (e) {
                t = e;
                continue;
            }
            Node prototype = resolve_impl(prefix);
            if (!prototype) {
                auto d = prefix;
                d.back() = default_key(d.back());
                prototype = resolve_impl(d);
            }
            if (!prototype || scalar(prototype))
                throw Error("No object/default to create instance: " + ps[i]);
            auto nn = xmlNewChild(t->node, nullptr, BAD_CAST name(ps[i]).c_str(), nullptr);
            auto b = ps[i].find('[');
            if (b != std::string::npos)
                xmlSetProp(nn, BAD_CAST "id",
                           BAD_CAST ps[i].substr(b + 1, ps[i].size() - b - 2).c_str());
            origins_[nn] = origins_.at(t->node);
            t->kids.push_back({nn, {}});
            t = &t->kids.back();
        }
        target = resolve_impl(ps);
    }
    if (!target || !scalar(target))
        throw Error("Unknown scalar path: " + path);
    if (!value.is_null()) {
        if (!value.is_string())
            throw Error("Patch values must be strings or null");
        validate_value(target, value.get<std::string>());
    }
    Tree *t = &tree_;
    for (size_t i = 0; i < ps.size(); i++) {
        auto it = std::find_if(t->kids.begin(), t->kids.end(),
                               [&](const Tree &c) { return key(c.node) == ps[i]; });
        if (it == t->kids.end()) {
            if (value.is_null())
                throw Error("No explicit override to unset: " + path);
            auto prefix = std::vector<std::string>(ps.begin(), ps.begin() + i + 1);
            Node prototype = resolve_impl(prefix);
            if (!prototype)
                throw Error("Missing instance: " + ps[i]);
            Node nn = xmlNewChild(t->node, nullptr, prototype->name, nullptr);
            auto id = property(prototype, "id");
            if (!id.empty())
                xmlSetProp(nn, BAD_CAST "id", BAD_CAST id.c_str());
            if (i + 1 == ps.size())
                xmlSetProp(nn, BAD_CAST "type", BAD_CAST value_type(prototype).c_str());
            if (i + 1 == ps.size())
                for (auto k : {"type", "unit", "range"}) {
                    auto p = property(prototype, k);
                    if (!p.empty())
                        xmlSetProp(nn, BAD_CAST k, BAD_CAST p.c_str());
                }
            origins_[nn] = origins_.at(t->node);
            t->kids.push_back({nn, {}});
            it = t->kids.end() - 1;
        }
        if (i + 1 == ps.size()) {
            if (value.is_null()) {
                auto n = it->node;
                t->kids.erase(it);
                xmlUnlinkNode(n);
                xmlFreeNode(n);
            } else {
                auto bytes = value.get<std::string>();
                // Retain the scalar type even for empty strings or strings that look numeric.
                auto type = value_type(it->node);
                xmlSetProp(it->node, BAD_CAST "type", BAD_CAST type.c_str());
                xmlNodeSetContent(it->node, nullptr);
                xmlAddChild(it->node, xmlNewText(BAD_CAST bytes.c_str()));
            }
        } else
            t = &*it;
    }
    // Rebuild views after edits so repeated includes see the same updated source.
    tree_ = load(origins_.at(root()));
}
void Document::validate() const {
    for (auto &path : paths(false)) {
        auto n = resolve(path);
        if (scalar(n))
            validate_value(n, content(n));
    }
}
std::string serialize(xmlDocPtr doc) {
    xmlChar *bytes = nullptr;
    int size = 0;
    xmlDocDumpFormatMemoryEnc(doc, &bytes, &size, "UTF-8", 1);
    if (!bytes)
        throw Error("XML serialization failed");
    std::string out((char *)bytes, size);
    xmlFree(bytes);
    return out;
}
fs::path Document::save(const fs::path &output, bool in_place, bool bundle) {
    validate();
    auto input = origins_.at(root());
    if (in_place) {
        if (files_.size() != 1)
            throw Error("Use --output-bundle for included configurations; multi-file in-place "
                        "edits are disabled");
        if (!output.empty())
            throw Error("--output and --in-place are exclusive");
        atomic_write(input.string() + ".bak", read_file(input));
        atomic_write(input, serialize(files_.begin()->second->doc.get()), true);
        return input;
    }
    if (output.empty())
        throw Error("Specify --output or --output-bundle");
    if (files_.size() == 1 && !bundle) {
        if (fs::exists(output))
            throw Error("Output exists");
        atomic_write(output, serialize(files_.begin()->second->doc.get()));
        return output;
    }
    if (!bundle)
        throw Error("Included configurations require --output-bundle DIRECTORY");
    // Publish a complete self-contained bundle atomically. Preserve relative includes,
    // including ../ paths, by copying the common ancestor tree beneath the bundle.
    if (fs::exists(output))
        throw Error("Bundle output exists");
    fs::path common = input.parent_path();
    for (auto &[id, f] : files_)
        while (f->path.lexically_relative(common).string().rfind("..", 0) == 0)
            common = common.parent_path();
    auto stage = output.string() + ".tmp.XXXXXX";
    std::vector<char> namebuf(stage.begin(), stage.end());
    namebuf.push_back(0);
    if (!mkdtemp(namebuf.data()))
        throw Error("Cannot stage bundle");
    fs::path staging = namebuf.data();
    try {
        for (auto &[id, f] : files_) {
            auto dest = staging / f->path.lexically_relative(common);
            fs::create_directories(dest.parent_path());
            atomic_write(dest, serialize(f->doc.get()));
        }
        fs::rename(staging, output);
    } catch (...) {
        fs::remove_all(staging);
        throw;
    }
    return output / input.lexically_relative(common);
}
} // namespace xcfg
