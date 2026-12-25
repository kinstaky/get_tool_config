#include "config_diff.h"
#include <functional>
#include <regex>
void show(const J &out, const Args &a) {
    if (a.get("--format", "text") == "json") {
        emit(out, a);
        return;
    }
    if (out.contains("mode") && out.contains("changes")) {
        std::cout << xcfg::render_diff(out);
    } else if (out.contains("parameters")) {
        for (auto &r : out["parameters"]) {
            std::cout << r["path"].get<std::string>();
            if (r.contains("value"))
                std::cout << " = " << r["value"].get<std::string>() << " "
                          << r["unit"].get<std::string>();
            std::cout << '\n';
        }
    } else if (out.contains("parameter")) {
        auto &r = out["parameter"];
        std::cout << r["path"].get<std::string>();
        if (r.contains("value"))
            std::cout << " = " << r["value"].get<std::string>() << " "
                      << r["unit"].get<std::string>() << " (" << r["type"].get<std::string>()
                      << ")";
        std::cout << "\nSource: " << r["source_file"].get<std::string>() << ":" << r["source_line"]
                  << " " << r["source_path"].get<std::string>()
                  << (r["inherited"].get<bool>() ? " (inherited)" : "") << '\n';
        if (r.contains("range"))
            std::cout << "Range: " << r["range"].get<std::string>() << '\n';
        if (!r["documentation"].get<std::string>().empty())
            std::cout << r["documentation"].get<std::string>() << '\n';
    } else
        emit(out, a);
}
int main(int argc, char **argv) {
    try {
        Args a(argc, argv,
               {"--in-place", "--create-instance", "--create-scalar", "--effective", "--stored",
                "--preview", "--expand", "--metadata"});
        a.allowed({"--output", "--output-bundle", "--in-place", "--create-instance",
                   "--create-scalar", "--effective", "--stored", "--preview", "--query",
                   "--patch", "--select", "--scope", "--expand", "--metadata", "--type",
                   "--unit"});
        if (a.has("--version")) {
            std::cout << "daq-config 0.2.0\n";
            return 0;
        }
        if (a.has("--help") || a.pos.empty()) {
            std::cout
                << "daq-config list|find|get|explain|set|unset|apply|validate|diff FILE [PATH] "
                   "[VALUE]\n\nPaths: Node[CoBo].Instance[0].Module.readoutDepth\nget/explain use "
                   "effective values; --stored shows literal declarations.\nlist uses stored "
                   "values; --effective expands inheritance.\n"
                   "diff resolves effective values and groups all changed siblings by default.\n"
                   "diff options: --stored --expand --metadata --scope PATH --format "
                   "text|json\nset FILE PATH VALUE --output "
                   "NEW.xcfg\nset FILE PATH VALUE --in-place (creates FILE.bak)\n"
                   "set FILE PATH VALUE --create-scalar --type int --unit 10ns "
                   "--output NEW.xcfg (absent leaf under a concrete object)\napply FILE "
                   "--patch edits.json --output NEW.xcfg\nset FILE --select "
                   "'.*channel\\[[0-9]+\\].threshold' VALUE --preview\nIncludes: use "
                   "--output-bundle NEW_DIRECTORY to copy the complete bundle.\nOptions: --format "
                   "text|json --query TEXT --create-instance --preview\n";
            return 0;
        }
        if (a.get("--format", "text") != "text" && a.get("--format") != "json")
            throw Error("Format must be text or json");
        if (a.pos.size() < 2)
            throw Error("Input file required");
        auto command = a.pos[0];
        bool create_scalar = a.has("--create-scalar");
        if (create_scalar) {
            if (command != "set" || a.has("--select") || a.has("--patch") ||
                a.has("--create-instance") || a.has("--metadata"))
                throw Error("--create-scalar requires a single-path set without "
                            "--select/--patch/--create-instance/--metadata");
            if (a.get("--type") != "int")
                throw Error("--create-scalar requires --type int");
        } else if (a.has("--type") || a.has("--unit"))
            throw Error("--type and --unit require --create-scalar");
        if (a.has("--stored") && a.has("--effective"))
            throw Error("--stored and --effective are exclusive");
        xcfg::Document doc(a.pos[1]);
        J out = envelope();
        if (command == "get" || command == "explain") {
            if (a.pos.size() != 3)
                throw Error("Expected FILE PATH");
            out["parameter"] = doc.describe(a.pos[2], !a.has("--stored"));
        } else if (command == "list" || command == "find") {
            J rows = J::array();
            auto query = a.get("--query", a.pos.size() > 2 ? a.pos[2] : "");
            for (auto &p : doc.paths(a.has("--effective"))) {
                auto row = doc.describe(p, a.has("--effective"));
                if (p.find(query) != p.npos ||
                    row["documentation"].get<std::string>().find(query) != std::string::npos)
                    rows.push_back(row);
            }
            out["parameters"] = rows;
        } else if (command == "validate") {
            doc.validate();
            out["valid"] = true;
            out["validation"] = "XCFG structure/types/ranges; hardware behavior is not validated";
        } else if (command == "diff") {
            if (a.pos.size() != 3)
                throw Error("Expected FILE OTHER_FILE");
            xcfg::Document other(a.pos[2]);
            xcfg::DiffOptions options;
            options.stored = a.has("--stored");
            options.aggregate = !a.has("--expand");
            options.metadata = a.has("--metadata");
            options.scope = a.get("--scope");
            out = xcfg::diff(doc, other, options);
        } else if (command == "set" || command == "unset" || command == "apply") {
            J edits = J::array();
            if (command == "apply") {
                if (!a.has("--patch"))
                    throw Error("--patch required");
                edits = J::parse(read_file(a.get("--patch")));
                if (!edits.is_array())
                    throw Error("Patch must be an array");
            } else if (a.has("--select")) {
                if (command != "set" || a.pos.size() != 3)
                    throw Error("Bulk set syntax: set FILE --select REGEX VALUE");
                std::regex selection(a.get("--select"));
                for (auto &p : doc.paths(true))
                    if (std::regex_match(p, selection) && doc.describe(p).contains("value"))
                        edits.push_back({{"path", p}, {"value", a.pos[2]}});
                if (edits.empty())
                    throw Error("Selection matched no scalars");
            } else {
                if (a.pos.size() != (command == "set" ? 4u : 3u))
                    throw Error("Expected FILE PATH [VALUE]");
                edits.push_back(
                    {{"path", a.pos[2]}, {"value", command == "set" ? J(a.pos[3]) : J(nullptr)}});
            }
            for (auto &e : edits)
                doc.edit(e.at("path").get<std::string>(), e.at("value"),
                         a.has("--create-instance"), create_scalar ? a.get("--type") : "",
                         create_scalar ? a.get("--unit") : "");
            doc.validate();
            out["changes"] = edits;
            if (a.has("--preview"))
                out["preview"] = true;
            else {
                if (a.has("--output") && a.has("--output-bundle"))
                    throw Error("Choose one output destination");
                auto dest = a.get("--output-bundle", a.get("--output"));
                auto root_output = doc.save(dest, a.has("--in-place"), a.has("--output-bundle"));
                out["root_config"] = root_output.string();
                out["output"] = a.has("--in-place") ? a.pos[1] : dest;
            }
        } else
            throw Error("Unknown command: " + command);
        show(out, a);
        return 0;
    } catch (const std::exception &e) {
        return failure(e);
    }
}
