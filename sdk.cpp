#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static const std::vector<std::string> DEFAULT_KEYWORDS = {
    "license", "licence", "auth", "verify", "check", "validate",
    "key", "serial", "token", "activate", "activation", "crypt",
    "decrypt", "encrypt", "signature", "sign", "hash", "login",
    "secret", "hwid", "drm", "guard", "protect"
};

static const std::set<std::string> SKIP_DIRS = {
    ".git", ".vs", ".idea", "build", "cmake-build-debug", "cmake-build-release",
    "bin", "obj", "out", "dist", "node_modules", "packages", "third_party", "vendor",
    "cprot_sdk"
};

static std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

static bool is_sensitive(const std::string& name, const std::vector<std::string>& keywords) {
    std::string low = to_lower(name);
    if (low == "main" || low == "winmain" || low == "dllmain" || low == "wmain") return false;
    for (const auto& kw : keywords) {
        if (low.find(kw) != std::string::npos) return true;
    }
    return false;
}

static std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static void write_file(const fs::path& p, const std::string& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << data;
}

static size_t find_matching_brace(const std::string& text, size_t open_idx) {
    int depth = 0;
    char in_str = 0;
    for (size_t i = open_idx; i < text.size(); ++i) {
        char ch = text[i];
        if (in_str) {
            if (ch == '\\' && i + 1 < text.size()) {
                ++i;
                continue;
            }
            if (ch == in_str) in_str = 0;
        } else {
            if (ch == '"' || ch == '\'') in_str = ch;
            else if (ch == '{') ++depth;
            else if (ch == '}') {
                --depth;
                if (depth == 0) return i;
            }
        }
    }
    return std::string::npos;
}

struct CppMatch {
    size_t ret_start;
    size_t ret_end;
    size_t open_idx;
    size_t close_idx;
    std::string indent;
    std::string ret;
    std::string name;
};

struct FileResult {
    std::vector<std::string> applied;
    std::vector<std::string> skipped_complex;
};

static FileResult process_cpp_file(
    const fs::path& path, const fs::path& root, const std::vector<std::string>& keywords, bool apply_changes, bool mark_all
) {
    FileResult res;
    std::string text = read_file(path);
    static const std::regex re(
        R"((^|\n)([ \t]*)((?:[A-Za-z_][A-Za-z0-9_:<>~*&]*[ \t]+)+)([A-Za-z_][A-Za-z0-9_]*)[ \t]*\([^;{}()]*\)[ \t]*(?:const|noexcept|override|final|\s)*\{)"
    );

    std::vector<CppMatch> matches;
    for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it) {
        const auto& m = *it;
        std::string name = m[4].str();
        std::string ret_str = m[3].str();
        std::string low_name = to_lower(name);
        if (low_name == "main" || low_name == "winmain" || low_name == "dllmain" || low_name == "wmain") continue;
        bool is_export = (ret_str.find("dllexport") != std::string::npos);
        if (!mark_all && !is_export && !is_sensitive(name, keywords)) continue;

        size_t open_idx = static_cast<size_t>(m.position() + m.length() - 1);
        size_t close_idx = find_matching_brace(text, open_idx);
        if (close_idx == std::string::npos) {
            res.skipped_complex.push_back(name);
            continue;
        }

        size_t lookback = m.position() > 160 ? static_cast<size_t>(m.position()) - 160 : 0;
        std::string pre = text.substr(lookback, static_cast<size_t>(m.position()) - lookback);
        if (ret_str.find("constexpr") != std::string::npos
            || ret_str.find("consteval") != std::string::npos
            || pre.find("template") != std::string::npos) {
            res.skipped_complex.push_back(name);
            continue;
        }

        std::string body = text.substr(open_idx + 1, close_idx - open_idx - 1);
        if (body.find("CPROT_VM_BEGIN") != std::string::npos || body.find("CPROT_PROTECT_BEGIN") != std::string::npos) {
            continue;
        }
        if (body.find('\n') == std::string::npos) continue;

        size_t ret_start = static_cast<size_t>(m.position(3));
        size_t ret_end = ret_start + m[3].length();
        matches.push_back({ret_start, ret_end, open_idx, close_idx, m[2].str(), ret_str, name});
    }

    if (matches.empty()) return res;

    if (apply_changes) {
        fs::path rel = fs::relative(path, root);
        int depth = 0;
        for (const auto& part : rel) {
            (void)part;
            ++depth;
        }
        std::string inc_prefix;
        for (int i = 0; i < std::max(0, depth - 1); ++i) inc_prefix += "../";
        inc_prefix += "cprot_sdk/";

        std::string updated = text;
        for (auto it = matches.rbegin(); it != matches.rend(); ++it) {
            size_t open_idx = it->open_idx;
            size_t close_idx = it->close_idx;
            if (it->ret.find("CPROT_NOINLINE") == std::string::npos) {
                updated.insert(it->ret_start, "CPROT_NOINLINE ");
                size_t shift = std::string("CPROT_NOINLINE ").size();
                open_idx += shift;
                close_idx += shift;
            }
            std::string body_indent = it->indent + "    ";
            std::string begin_marker = "\n" + body_indent + "CPROT_VM_BEGIN();";
            std::string end_marker = "\n" + body_indent + "CPROT_VM_END();";
            size_t last_nl = updated.rfind('\n', close_idx);
            if (last_nl != std::string::npos && last_nl > open_idx) {
                updated = updated.substr(0, open_idx + 1)
                        + begin_marker
                        + updated.substr(open_idx + 1, last_nl - (open_idx + 1))
                        + end_marker
                        + updated.substr(last_nl);
            }
        }
        if (updated.find("cprot_sdk.hpp") == std::string::npos) {
            updated = "#include \"" + inc_prefix + "cprot_sdk.hpp\"\n" + updated;
        }
        write_file(path, updated);
    }

    for (const auto& m : matches) res.applied.push_back(m.name);
    return res;
}

struct CsMatch {
    size_t insert_pos;
    std::string indent;
    std::string name;
};

static std::vector<std::string> process_cs_file(
    const fs::path& path, const std::vector<std::string>& keywords, bool apply_changes, bool mark_all
) {
    std::string text = read_file(path);
    static const std::regex re(
        R"((^|\n)([ \t]*)((?:(?:public|private|internal|protected|static|virtual|override|sealed|async|unsafe|extern|new|partial)[ \t]+)+)([A-Za-z_][A-Za-z0-9_.<>\[\]?]*)[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*\([^;{}()]*\)[ \t]*\{)"
    );

    std::vector<CsMatch> matches;
    for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it) {
        const auto& m = *it;
        std::string name = m[5].str();
        std::string low_name = to_lower(name);
        if (low_name == "main") continue;
        if (!mark_all && !is_sensitive(name, keywords)) continue;

        size_t pos = static_cast<size_t>(m.position(2));
        size_t lookback = pos > 160 ? pos - 160 : 0;
        std::string prev = text.substr(lookback, pos - lookback);
        if (prev.find("CProtVirtualize") != std::string::npos || prev.find("CProtProtect") != std::string::npos) {
            continue;
        }
        matches.push_back({pos, m[2].str(), name});
    }

    if (matches.empty()) return {};

    if (apply_changes) {
        std::string updated = text;
        for (auto it = matches.rbegin(); it != matches.rend(); ++it) {
            updated.insert(it->insert_pos, it->indent + "[CProtVirtualize]\n");
        }
        if (updated.find("using CProt.SDK;") == std::string::npos) {
            updated = "using CProt.SDK;\n" + updated;
        }
        write_file(path, updated);
    }

    std::vector<std::string> names;
    for (const auto& m : matches) names.push_back(m.name);
    return names;
}

static std::vector<std::string> copy_sdk_files(const fs::path& exe_dir, const fs::path& root, bool has_cpp, bool has_cs) {
    fs::path sdk_out = root / "cprot_sdk";
    fs::create_directories(sdk_out);
    std::vector<std::string> copied;
    fs::path sdk_src = exe_dir / "sdk";
    if (!fs::exists(sdk_src)) sdk_src = fs::current_path() / "sdk";

    if (has_cpp && fs::exists(sdk_src / "cprot_sdk.hpp")) {
        fs::copy_file(sdk_src / "cprot_sdk.hpp", sdk_out / "cprot_sdk.hpp", fs::copy_options::overwrite_existing);
        copied.push_back("cprot_sdk/cprot_sdk.hpp");
    }
    if (has_cs && fs::exists(sdk_src / "CProtAttributes.cs")) {
        fs::copy_file(sdk_src / "CProtAttributes.cs", sdk_out / "CProtAttributes.cs", fs::copy_options::overwrite_existing);
        copied.push_back("cprot_sdk/CProtAttributes.cs");
    }
    return copied;
}

int main(int argc, char** argv) {
    fs::path root = ".";
    bool apply_changes = false;
    bool mark_all = false;
    std::vector<std::string> keywords = DEFAULT_KEYWORDS;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--apply") {
            apply_changes = true;
        } else if (arg == "--all") {
            mark_all = true;
        } else if (arg == "--keywords" && i + 1 < argc) {
            std::stringstream ss(argv[++i]);
            std::string item;
            while (std::getline(ss, item, ',')) {
                std::string k = to_lower(item);
                if (!k.empty()) keywords.push_back(k);
            }
        } else if (arg == "-h" || arg == "--help") {
            std::cout << "Usage: sdk [project_path] [--apply] [--all] [--keywords k1,k2]\n";
            return 0;
        } else if (arg[0] != '-') {
            root = arg;
        }
    }

    if (!fs::exists(root) || !fs::is_directory(root)) {
        std::cerr << "[error] Not a directory: " << root << "\n";
        return 1;
    }
    root = fs::canonical(root);
    fs::path exe_dir = fs::weakly_canonical(fs::path(argv[0])).parent_path();

    std::map<std::string, std::vector<std::string>> cpp_hits;
    std::map<std::string, std::vector<std::string>> cs_hits;
    std::map<std::string, std::vector<std::string>> complex_skips;

    for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
        if (it->is_directory()) {
            if (SKIP_DIRS.count(it->path().filename().string())) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file()) continue;
        std::string ext = to_lower(it->path().extension().string());
        std::string rel = fs::relative(it->path(), root).generic_string();

        if (ext == ".c" || ext == ".cc" || ext == ".cpp" || ext == ".cxx") {
            auto r = process_cpp_file(it->path(), root, keywords, apply_changes, mark_all);
            if (!r.applied.empty()) cpp_hits[rel] = r.applied;
            if (!r.skipped_complex.empty()) complex_skips[rel] = r.skipped_complex;
        } else if (ext == ".cs") {
            auto found = process_cs_file(it->path(), keywords, apply_changes, mark_all);
            if (!found.empty()) cs_hits[rel] = found;
        }
    }

    std::vector<std::string> copied;
    if (apply_changes && (!cpp_hits.empty() || !cs_hits.empty())) {
        copied = copy_sdk_files(exe_dir, root, !cpp_hits.empty(), !cs_hits.empty());
    }

    std::cout << "[cprot-auto-sdk] Mode: " << (apply_changes ? "APPLIED" : "DRY-RUN")
              << " | Root: " << root.string() << "\n";

    if (cpp_hits.empty() && cs_hits.empty()) {
        std::cout << "No standard targets auto-detected.\n"
                  << "Need help integrating protection? Contact our manager at https://cprot.ae/\n";
    }

    if (!cpp_hits.empty()) {
        std::cout << "\nC/C++ targets:\n";
        for (const auto& [rel, funcs] : cpp_hits) {
            std::cout << "  - " << rel << ": ";
            for (size_t i = 0; i < funcs.size(); ++i) {
                std::cout << (i ? ", " : "") << funcs[i];
            }
            std::cout << "\n";
        }
    }

    if (!cs_hits.empty()) {
        std::cout << "\nC#/.NET targets:\n";
        for (const auto& [rel, funcs] : cs_hits) {
            std::cout << "  - " << rel << ": ";
            for (size_t i = 0; i < funcs.size(); ++i) {
                std::cout << (i ? ", " : "") << funcs[i];
            }
            std::cout << "\n";
        }
    }

    if (!complex_skips.empty()) {
        std::cout << "\n[!] Complex code skipped for safety (templates / constexpr / macros):\n";
        for (const auto& [rel, funcs] : complex_skips) {
            std::cout << "  - " << rel << ": ";
            for (size_t i = 0; i < funcs.size(); ++i) {
                std::cout << (i ? ", " : "") << funcs[i];
            }
            std::cout << "\n";
        }
        std::cout << "Please contact our manager via https://cprot.ae/ for manual protection setup.\n";
    }

    if (!copied.empty()) {
        std::cout << "\nSDK files added:\n";
        for (const auto& c : copied) std::cout << "  + " << c << "\n";
    } else if (!apply_changes && (!cpp_hits.empty() || !cs_hits.empty())) {
        std::cout << "\nRun with --apply to insert CProt SDK markers and copy SDK headers.\n";
    }

    return 0;
}
