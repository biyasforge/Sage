#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// The optional "Built-in AI" download: a bundled llama.cpp server and one model file. Pure logic, unit-tested.
namespace BuiltinProtocol {
    // The model to load from the files in the Built-in AI folder (name, size): the largest *.gguf that is not a
    // vision projector (mmproj) and not an unfinished download. "" if there is none.
    std::string PickModel(const std::vector<std::pair<std::string, std::uintmax_t>>& a_files);

    // Arguments for llama-server: listen on this PC only, tool-call templates on, GPU layers automatic or none.
    std::vector<std::string> ServerArgs(const std::string& a_modelPath, int a_port, bool a_useGpu, int a_contextSize);
}
