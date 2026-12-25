#pragma once
#include "common.h"
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <memory>
namespace xcfg {
using Node = xmlNode *;
std::string property(Node n, const char *name);
std::string key(Node n);
std::string content(Node n);
std::vector<Node> children(Node n);
bool scalar(Node n);
std::vector<std::string> split(const std::string &path);
struct File {
    fs::path path;
    std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> doc{nullptr, xmlFreeDoc};
};
struct Tree {
    Node node;
    std::vector<Tree> kids;
};
class Document {
    std::map<std::string, std::unique_ptr<File>> files_;
    std::vector<fs::path> stack_;
    Tree load(const fs::path &path);
    Tree build(Node node, const fs::path &path);
    Tree tree_;
    std::map<Node, fs::path> origins_;
    Node resolve_impl(const std::vector<std::string> &path) const;
    Tree *explicit_tree(const std::vector<std::string> &path);

  public:
    explicit Document(const fs::path &path);
    const Tree &tree() const {
        return tree_;
    }
    Node root() const {
        return tree_.node;
    }
    Node resolve(const std::string &path) const;
    std::vector<std::string> paths(bool effective, bool include_defaults = true,
                                   const std::string &scope = "") const;
    J describe(const std::string &path, bool effective = true) const;
    void edit(const std::string &path, const J &value, bool create = false,
              const std::string &scalar_type = "", const std::string &scalar_unit = "");
    void validate() const;
    fs::path save(const fs::path &output, bool in_place, bool bundle = false);
};
std::string value_type(Node n);
J typed_value(Node n);
void validate_value(Node n, const std::string &value);
} // namespace xcfg
