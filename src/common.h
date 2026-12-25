#pragma once
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
using J = nlohmann::ordered_json;
namespace fs = std::filesystem;
struct Error : std::runtime_error {
    int code;
    Error(std::string message, int status = 2) : std::runtime_error(message), code(status) {}
};
struct Args {
    std::map<std::string, std::string> opt;
    std::set<std::string> flags;
    std::vector<std::string> pos;
    Args(int n, char **v, const std::set<std::string> &switches = {}) {
        bool literal = false;
        for (int i = 1; i < n; i++) {
            std::string s = v[i];
            if (s == "--") {
                literal = true;
                continue;
            }
            if (!literal && s.rfind("--", 0) == 0) {
                if (s == "--help" || s == "--version" || switches.count(s))
                    flags.insert(s);
                else {
                    if (i + 1 == n)
                        throw Error("Missing value for " + s);
                    if (opt.count(s))
                        throw Error("Repeated option: " + s);
                    opt[s] = v[++i];
                }
            } else
                pos.push_back(s);
        }
    }
    std::string get(const std::string &s, std::string d = "") const {
        auto i = opt.find(s);
        return i == opt.end() ? d : i->second;
    }
    bool has(const std::string &s) const {
        return flags.count(s) || opt.count(s);
    }
    void allowed(std::set<std::string> names) const {
        names.insert("--format");
        names.insert("--help");
        names.insert("--version");
        for (auto &p : opt)
            if (!names.count(p.first))
                throw Error("Unknown option: " + p.first);
        for (auto &p : flags)
            if (!names.count(p))
                throw Error("Unknown option: " + p);
    }
};
inline double number(const std::string &s) {
    size_t n = 0;
    double v;
    try {
        v = std::stod(s, &n);
    } catch (...) {
        throw Error("Expected number: " + s);
    }
    if (n != s.size() || !std::isfinite(v))
        throw Error("Expected finite number: " + s);
    return v;
}
inline long long integer(const std::string &s) {
    size_t n = 0;
    long long v;
    try {
        v = std::stoll(s, &n, 10);
    } catch (...) {
        throw Error("Expected integer: " + s);
    }
    if (n != s.size())
        throw Error("Expected integer: " + s);
    return v;
}
inline std::string read_file(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    if (!in)
        throw Error("Cannot read " + p.string());
    return std::string(std::istreambuf_iterator<char>(in), {});
}
inline void atomic_write(const fs::path &dest, const std::string &data, bool replace = false) {
    if (fs::exists(dest) && !replace)
        throw Error("Output already exists: " + dest.string());
    auto temp = dest.string() + ".tmp.XXXXXX";
    std::vector<char> path(temp.begin(), temp.end());
    path.push_back(0);
    int fd = mkstemp(path.data());
    if (fd < 0)
        throw Error("Cannot create temporary output: " + std::string(strerror(errno)));
    try {
        size_t offset = 0;
        while (offset < data.size()) {
            auto n = write(fd, data.data() + offset, data.size() - offset);
            if (n < 0) {
                if (errno == EINTR)
                    continue;
                throw Error("Write failed");
            }
            offset += size_t(n);
        }
        if (replace && fs::exists(dest)) {
            struct stat status{};
            if (stat(dest.c_str(), &status) || fchmod(fd, status.st_mode & 0777))
                throw Error("Cannot preserve output permissions");
        }
        if (fsync(fd))
            throw Error("Output sync failed");
        close(fd);
        fd = -1;
        if (replace) {
            if (rename(path.data(), dest.c_str()))
                throw Error("Atomic rename failed");
        } else {
            if (link(path.data(), dest.c_str()))
                throw Error("Cannot publish output (destination exists or link failed)");
            unlink(path.data());
        }
    } catch (...) {
        if (fd >= 0)
            close(fd);
        unlink(path.data());
        throw;
    }
}
inline J envelope() {
    return {{"schema_version", 1}, {"tool_version", "0.2.0"}};
}
inline void emit(const J &j, const Args &a) {
    std::cout << j.dump(a.get("--format", "text") == "text" ? 2 : -1) << '\n';
}
inline int failure(const std::exception &e) {
    auto p = dynamic_cast<const Error *>(&e);
    int code = p ? p->code : 2;
    std::cerr << J{{"schema_version", 1},
                   {"tool_version", "0.2.0"},
                   {"error", e.what()},
                   {"exit_code", code}}
                     .dump()
              << '\n';
    return code;
}
