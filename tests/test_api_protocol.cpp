#include "doctest.h"
#include "ApiProtocol.h"

using namespace ApiProtocol;
using nlohmann::json;

TEST_CASE("presets: the eight providers with their addresses") {
    const auto& p = Presets();
    REQUIRE(p.size() == 8);
    auto find = [&](const std::string& n) -> const Preset* {
        for (auto& x : p) if (x.name == n) return &x;
        return nullptr;
    };
    REQUIRE(find("Google Gemini"));
    CHECK(find("Google Gemini")->baseUrl == "https://generativelanguage.googleapis.com/v1beta/openai");
    CHECK(find("OpenAI")->baseUrl == "https://api.openai.com/v1");
    CHECK(find("Ollama")->baseUrl == "http://localhost:11434/v1");
    CHECK_FALSE(find("Ollama")->needsKey);
    CHECK_FALSE(find("LM Studio")->needsKey);
    CHECK(find("OpenRouter")->needsKey);
    REQUIRE(find("Custom"));
    CHECK(find("Custom")->baseUrl.empty());
}

TEST_CASE("request: model, system first, tools as functions") {
    std::vector<Turn> turns{ { "system", "You are Sage." }, { "user", "Report." } };
    std::vector<ToolSpec> tools{ { "get_player_status", "Player status", json{ { "type", "object" } } } };
    const json body = BuildRequest("gpt-4.1-mini", turns, tools, false);
    CHECK(body["model"] == "gpt-4.1-mini");
    REQUIRE(body["messages"].size() == 2);
    CHECK(body["messages"][0]["role"] == "system");
    CHECK(body["messages"][1]["content"] == "Report.");
    CHECK(body["tools"][0]["type"] == "function");
    CHECK(body["tools"][0]["function"]["name"] == "get_player_status");
    CHECK(body["tools"][0]["function"]["parameters"]["type"] == "object");
}

TEST_CASE("request: no tools key when there are no tools") {
    const json body = BuildRequest("m", { { "user", "hi" } }, {}, false);
    CHECK_FALSE(body.contains("tools"));
}

TEST_CASE("request: assistant tool calls and tool results keep their links") {
    Turn a{ "assistant", "" };
    a.toolCalls = json::array({ { { "id", "c1" }, { "type", "function" }, { "function", { { "name", "x" }, { "arguments", "{}" } } } } });
    Turn t{ "tool", "result text" };
    t.toolCallId = "c1";
    const json body = BuildRequest("m", { { "user", "q" }, a, t }, {}, false);
    CHECK(body["messages"][1]["tool_calls"][0]["id"] == "c1");
    CHECK(body["messages"][2]["role"] == "tool");
    CHECK(body["messages"][2]["tool_call_id"] == "c1");
    CHECK(body["messages"][2]["content"] == "result text");
}

TEST_CASE("request: an image is only sent to models that can see") {
    Turn img{ "user", "Screenshot from look_at_screen" };
    img.imageDataUrl = "data:image/jpeg;base64,AAAA";
    const json seeing = BuildRequest("m", { img }, {}, true);
    REQUIRE(seeing["messages"][0]["content"].is_array());
    CHECK(seeing["messages"][0]["content"][1]["type"] == "image_url");
    CHECK(seeing["messages"][0]["content"][1]["image_url"]["url"] == "data:image/jpeg;base64,AAAA");
    const json blind = BuildRequest("m", { img }, {}, false);
    CHECK(blind["messages"][0]["content"].is_string());
}

TEST_CASE("reply: plain text") {
    std::string err;
    auto r = ParseReply(R"({"choices":[{"message":{"role":"assistant","content":"Hi"}}]})", err);
    REQUIRE(r);
    CHECK(r->text == "Hi");
    CHECK(r->calls.empty());
}

TEST_CASE("reply: tool calls with parsed arguments") {
    std::string err;
    auto r = ParseReply(R"({"choices":[{"message":{"role":"assistant","content":null,"tool_calls":[
        {"id":"call_1","type":"function","function":{"name":"search_game_data","arguments":"{\"x\":1}"}}]}}]})", err);
    REQUIRE(r);
    REQUIRE(r->calls.size() == 1);
    CHECK(r->calls[0].id == "call_1");
    CHECK(r->calls[0].name == "search_game_data");
    CHECK(r->calls[0].argsValid);
    CHECK(r->calls[0].args["x"] == 1);
    CHECK(r->assistantToolCalls.is_array());
    CHECK(r->text.empty());
}

TEST_CASE("reply: broken tool arguments become an empty object, flagged") {
    std::string err;
    auto r = ParseReply(R"({"choices":[{"message":{"tool_calls":[{"id":"c","function":{"name":"n","arguments":"{bad"}}]}}]})", err);
    REQUIRE(r);
    REQUIRE(r->calls.size() == 1);
    CHECK_FALSE(r->calls[0].argsValid);
    CHECK(r->calls[0].args.is_object());
    CHECK(r->calls[0].args.empty());
}

TEST_CASE("reply: arguments already given as an object are accepted") {
    std::string err;
    auto r = ParseReply(R"({"choices":[{"message":{"tool_calls":[{"id":"c","function":{"name":"n","arguments":{"y":2}}}]}}]})", err);
    REQUIRE(r);
    CHECK(r->calls[0].argsValid);
    CHECK(r->calls[0].args["y"] == 2);
}

TEST_CASE("reply: a missing id gets a generated one so results can link back") {
    std::string err;
    auto r = ParseReply(R"({"choices":[{"message":{"tool_calls":[{"function":{"name":"n","arguments":"{}"}}]}}]})", err);
    REQUIRE(r);
    CHECK_FALSE(r->calls[0].id.empty());
    CHECK(r->assistantToolCalls[0]["id"] == r->calls[0].id);
}

TEST_CASE("reply: nonsense gives an error, not a crash") {
    std::string err;
    CHECK_FALSE(ParseReply("{}", err));
    CHECK_FALSE(err.empty());
    err.clear();
    CHECK_FALSE(ParseReply("not json", err));
    CHECK_FALSE(err.empty());
}

TEST_CASE("errors in plain words") {
    CHECK(ErrorText(401, "", "OpenAI").find("key") != std::string::npos);
    CHECK(ErrorText(403, "", "OpenAI").find("key") != std::string::npos);
    CHECK(ErrorText(404, "", "OpenAI").find("model") != std::string::npos);
    CHECK(ErrorText(429, "", "OpenAI").find("wait") != std::string::npos);
    CHECK(ErrorText(503, "", "OpenAI").find("OpenAI") != std::string::npos);
    CHECK(ErrorText(400, R"({"error":{"message":"Unknown parameter"}})", "X").find("Unknown parameter") != std::string::npos);
}

TEST_CASE("tool rejection is recognised only on a 400 that talks about tools") {
    CHECK(IsToolRejection(400, "this model does not support tools"));
    CHECK(IsToolRejection(400, "Function calling is not enabled"));
    CHECK_FALSE(IsToolRejection(400, "bad json"));
    CHECK_FALSE(IsToolRejection(500, "tools"));
}

TEST_CASE("trim keeps the system turn and the last question") {
    std::vector<Turn> h{ { "system", std::string(50, 's') } };
    for (int i = 0; i < 10; ++i) {
        h.push_back({ "user", "question " + std::to_string(i) + std::string(40, 'q') });
        h.push_back({ "assistant", "answer " + std::to_string(i) + std::string(40, 'a') });
    }
    h.push_back({ "user", "last question" });
    const auto t = Trim(h, 200);
    REQUIRE(t.size() >= 2);
    CHECK(t.front().role == "system");
    CHECK(t.back().text == "last question");
    CHECK(t.size() < h.size());
}

TEST_CASE("trim never separates a tool call from its results") {
    Turn a{ "assistant", "" };
    a.toolCalls = json::array({ { { "id", "c1" } } });
    Turn r1{ "tool", std::string(100, 'r') };
    r1.toolCallId = "c1";
    std::vector<Turn> h{ { "system", "s" }, { "user", "old" }, a, r1, { "assistant", "old answer" }, { "user", std::string(60, 'n') } };
    for (std::size_t budget : { 50u, 120u, 200u, 400u }) {
        CAPTURE(budget);
        const auto t = Trim(h, budget);
        for (std::size_t i = 0; i < t.size(); ++i) {
            if (t[i].role == "tool") {
                REQUIRE(i > 0);
                CHECK((t[i - 1].role == "assistant" || t[i - 1].role == "tool"));
                bool callerKept = false;
                for (std::size_t j = 0; j < i; ++j) if (t[j].toolCalls.is_array()) callerKept = true;
                CHECK(callerKept);
            }
        }
        CHECK(t.back().role == "user");
    }
}

TEST_CASE("clip shortens long tool results") {
    CHECK(Clip("short", 100) == "short");
    const auto c = Clip(std::string(500, 'x'), 100);
    CHECK(c.size() < 130);
    CHECK(c.find("[cut]") != std::string::npos);
}

TEST_CASE("small models: a reply that only promises an action is caught") {
    using ApiProtocol::PromisesAction;
    CHECK(PromisesAction("Answer: I apologize. Let me immediately verify your actual inventory contents."));
    CHECK(PromisesAction("Report: I am re-scanning your inventory.\n\n[Scanning Inventory...]"));
    CHECK(PromisesAction("Answer: I found 3 spell tomes. I will start with the first one."));
    CHECK(PromisesAction("Je vais regarder ton inventaire."));
    CHECK_FALSE(PromisesAction("Answer: You learned Flames, Frostbite and Oakflesh."));
    CHECK_FALSE(PromisesAction("Notice: three bandits are 20 meters north of you."));
}

TEST_CASE("small models: copied context headers are removed") {
    CHECK(ApiProtocol::StripEcho("[Context: Sundas | HP 1/1] [Typed] give me gold\nAnswer: done") == "give me gold\nAnswer: done");
    CHECK(ApiProtocol::StripEcho("  [Context: x]\nAnswer: hi") == "Answer: hi");
    CHECK(ApiProtocol::StripEcho("Answer: [Context] is fine here") == "Answer: [Context] is fine here");
    CHECK(ApiProtocol::WithoutContext("[Context: a | b]\n[Typed] hello") == "[Typed] hello");
    CHECK(ApiProtocol::WithoutContext("[Typed] hello") == "[Typed] hello");
}

TEST_CASE("small models: questions about the game need a tool, chatter does not") {
    CHECK(ApiProtocol::AsksAboutGame("[Context: x]\n[Typed] what spells do i know?"));
    CHECK(ApiProtocol::AsksAboutGame("[Typed] give me 100 gold"));
    CHECK(ApiProtocol::AsksAboutGame("[Spoken] apprends-moi les sorts de mes livres"));
    CHECK_FALSE(ApiProtocol::AsksAboutGame("[Context: spell tome | gold]\n[Typed] hello sage, how are you?"));
    CHECK(ApiProtocol::PromisesAction("Answer: My apologies for the error. I have re-scanned your inventory correctly."));
    CHECK(ApiProtocol::ToolNudge().find("call the tool") != std::string::npos);
}
