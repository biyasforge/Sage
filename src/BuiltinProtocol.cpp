#include "BuiltinProtocol.h"

#include <algorithm>
#include <cctype>

namespace {
    std::string Lower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    bool EndsWith(const std::string& s, const std::string& suffix) {
        return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
    }
}

std::string BuiltinProtocol::PickModel(const std::vector<std::pair<std::string, std::uintmax_t>>& a_files) {
    std::string best;
    std::uintmax_t bestSize = 0;
    for (const auto& [name, size] : a_files) {
        const auto n = Lower(name);
        if (!EndsWith(n, ".gguf") || n.find("mmproj") != std::string::npos) continue;
        if (best.empty() || size > bestSize) {
            best = name;
            bestSize = size;
        }
    }
    return best;
}

std::vector<std::string> BuiltinProtocol::ServerArgs(const std::string& a_modelPath, int a_port, bool a_useGpu, int a_contextSize) {
    return { "-m", a_modelPath, "--host", "127.0.0.1", "--port", std::to_string(a_port), "-c", std::to_string(a_contextSize), "--jinja",
        "-ngl", a_useGpu ? "auto" : "0" };
}
