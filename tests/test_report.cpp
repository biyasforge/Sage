#include "doctest.h"
#include "Report.h"

TEST_CASE("problem report hides keys and the Windows user name") {
    const auto r = Report::Redact(
        "Authorization: Bearer sk-proj-abcDEF1234567890abcdef\n"
        "key sk-ant-api03-ABCDEFGHIJKL1234 used\n"
        "xi-api-key: 0123456789abcdef0123456789abcdef\n"
        "sApiKeyProtected=AQAAANCMnd8BFdERjHoAwE/Cl+sBAAAA\n"
        "random 9f8e7d6c5b4a39281706f5e4d3c2b1a0ffeeddcc token\n"
        "C:\\Users\\Jerome\\Documents\\My Games\\Skyrim Special Edition\\Sage\n"
        "C:/Users/biyas/AppData/Local\n"
        "model gpt-4.1-mini at https://api.openai.com/v1 is fine, ggml-large-v3-turbo-q5_0.bin too\n");
    CHECK(r.find("sk-proj") == std::string::npos);
    CHECK(r.find("sk-ant") == std::string::npos);
    CHECK(r.find("0123456789abcdef0123456789abcdef") == std::string::npos);
    CHECK(r.find("AQAAANCMnd8") == std::string::npos);
    CHECK(r.find("9f8e7d6c5b4a") == std::string::npos);
    CHECK(r.find("Jerome") == std::string::npos);
    CHECK(r.find("biyas") == std::string::npos);
    CHECK(r.find("C:\\Users\\<you>\\Documents") != std::string::npos);
    CHECK(r.find("C:/Users/<you>/AppData") != std::string::npos);
    CHECK(r.find("gpt-4.1-mini") != std::string::npos);
    CHECK(r.find("https://api.openai.com/v1") != std::string::npos);
    CHECK(r.find("ggml-large-v3-turbo-q5_0.bin") != std::string::npos);
    CHECK(r.find("[hidden]") != std::string::npos);
}

TEST_CASE("last lines and table") {
    CHECK(Report::LastLines("a\nb\nc\n", 2) == "b\nc\n");
    CHECK(Report::LastLines("a\nb", 5) == "a\nb");
    CHECK(Report::LastLines("a\nb", 0) == "");
    CHECK(Report::Table({ { "AI", "Codex" }, { "Voice", "Windows" } }) == "AI:    Codex\nVoice: Windows\n");
}
