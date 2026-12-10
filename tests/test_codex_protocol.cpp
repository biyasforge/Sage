#include "doctest.h"
#include "CodexProtocol.h"

#include <algorithm>

using namespace CodexProtocol;

namespace {
    bool Has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
    std::size_t Pos(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) - v.begin(); }
}

TEST_CASE("new question: exec with JSON output, read-only sandbox, Sage's tool server, question read from stdin") {
    const auto a = BuildArgs("http://127.0.0.1:5/mcp/t", "", "C:/Sage/codex", "C:/Sage/codex/answer.txt", "");
    REQUIRE_FALSE(a.empty());
    CHECK(a.front() == "exec");
    CHECK_FALSE(Has(a, "resume"));
    CHECK(Has(a, "--json"));
    CHECK(Has(a, "--skip-git-repo-check"));
    REQUIRE(Has(a, "--sandbox"));
    CHECK(a[Pos(a, "--sandbox") + 1] == "read-only");
    REQUIRE(Has(a, "-C"));
    CHECK(a[Pos(a, "-C") + 1] == "C:/Sage/codex");
    REQUIRE(Has(a, "-o"));
    CHECK(a[Pos(a, "-o") + 1] == "C:/Sage/codex/answer.txt");
    REQUIRE(Has(a, "-c"));
    CHECK(a[Pos(a, "-c") + 1] == "mcp_servers.sage.url=\"http://127.0.0.1:5/mcp/t\"");
    CHECK_FALSE(Has(a, "-m"));
    CHECK(a.back() == "-");
}

TEST_CASE("follow-up question resumes the session") {
    const auto a = BuildArgs("u", "gpt-5", "w", "o", "abc-123");
    REQUIRE(a.size() > 3);
    CHECK(a[0] == "exec");
    CHECK(a[1] == "resume");
    CHECK(a[2] == "abc-123");
    REQUIRE(Has(a, "-m"));
    CHECK(a[Pos(a, "-m") + 1] == "gpt-5");
    CHECK(a.back() == "-");
}

TEST_CASE("the player's words never go on the command line") {
    const auto a = BuildArgs("u", "", "w", "o", "");
    for (const auto& x : a) CHECK(x.find('&') == std::string::npos);
    CHECK(a.back() == "-");
}

TEST_CASE("session id is found in the JSON events") {
    CHECK(SessionIdFromEvent(R"({"type":"thread.started","thread_id":"abc"})") == "abc");
    CHECK(SessionIdFromEvent(R"({"msg":{"type":"session_configured","session_id":"x"}})") == "x");
    CHECK(SessionIdFromEvent(R"({"type":"item.completed"})").empty());
    CHECK(SessionIdFromEvent("not json").empty());
}

TEST_CASE("errors are found in the JSON events") {
    CHECK(ErrorFromEvent(R"({"type":"turn.failed","error":{"message":"boom"}})").find("boom") != std::string::npos);
    CHECK(ErrorFromEvent(R"({"type":"error","message":"no auth"})").find("no auth") != std::string::npos);
    CHECK(ErrorFromEvent(R"({"type":"item.completed"})").empty());
    CHECK(ErrorFromEvent("garbage").empty());
}
