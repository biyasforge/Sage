#include "doctest.h"
#include "ApiProtocol.h"
#include "BuiltinProtocol.h"

#include <algorithm>

using namespace BuiltinProtocol;

namespace {
    bool Has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
    std::size_t Pos(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) - v.begin(); }
}

TEST_CASE("model pick: the largest .gguf, ignoring vision projectors and unfinished downloads") {
    CHECK(PickModel({ { "Qwen3.5-4B-Q4_K_M.gguf", 3000 }, { "mmproj-Qwen3.5-4B-f16.gguf", 9000 } }) == "Qwen3.5-4B-Q4_K_M.gguf");
    CHECK(PickModel({ { "small.gguf", 10 }, { "big.GGUF", 20 } }) == "big.GGUF");
    CHECK(PickModel({ { "model.gguf.part", 3000 }, { "llama-server.exe", 5000 } }).empty());
    CHECK(PickModel({ { "mmproj.gguf", 100 } }).empty());
    CHECK(PickModel({}).empty());
}

TEST_CASE("server arguments: local only, chosen port, tool templates on") {
    const auto a = ServerArgs("C:/m/model.gguf", 5123, true, 8192);
    REQUIRE(Has(a, "-m"));
    CHECK(a[Pos(a, "-m") + 1] == "C:/m/model.gguf");
    REQUIRE(Has(a, "--host"));
    CHECK(a[Pos(a, "--host") + 1] == "127.0.0.1");
    REQUIRE(Has(a, "--port"));
    CHECK(a[Pos(a, "--port") + 1] == "5123");
    REQUIRE(Has(a, "-c"));
    CHECK(a[Pos(a, "-c") + 1] == "8192");
    CHECK(Has(a, "--jinja"));
    REQUIRE(Has(a, "-ngl"));
    CHECK(a[Pos(a, "-ngl") + 1] == "auto");
}

TEST_CASE("server arguments: graphics card off means no GPU layers") {
    const auto a = ServerArgs("m.gguf", 1, false, 4096);
    REQUIRE(Has(a, "-ngl"));
    CHECK(a[Pos(a, "-ngl") + 1] == "0");
}

TEST_CASE("request: extra fields are merged into the body") {
    nlohmann::json extra{ { "chat_template_kwargs", { { "enable_thinking", false } } } };
    const auto body = ApiProtocol::BuildRequest("m", { { "user", "hi" } }, {}, false, extra);
    CHECK(body["chat_template_kwargs"]["enable_thinking"] == false);
    CHECK(body["model"] == "m");
    const auto plain = ApiProtocol::BuildRequest("m", { { "user", "hi" } }, {}, false);
    CHECK_FALSE(plain.contains("chat_template_kwargs"));
}
