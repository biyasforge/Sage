#include "ApiProtocol.h"

#include <algorithm>
#include <cctype>

using nlohmann::json;

namespace {
    std::string Lower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    std::size_t SizeOf(const ApiProtocol::Turn& a_turn) {
        return a_turn.text.size() + (a_turn.toolCalls.is_null() ? 0 : a_turn.toolCalls.dump().size()) + 16;
    }

    std::string ProviderMessage(const std::string& a_body) {
        try {
            const json j = json::parse(a_body);
            if (j.contains("error")) {
                const auto& e = j["error"];
                if (e.is_object() && e.contains("message") && e["message"].is_string()) return e["message"].get<std::string>();
                if (e.is_string()) return e.get<std::string>();
            }
            if (j.contains("message") && j["message"].is_string()) return j["message"].get<std::string>();
        } catch (...) {
        }
        return a_body.size() > 200 ? a_body.substr(0, 200) : a_body;
    }
}

const std::vector<ApiProtocol::Preset>& ApiProtocol::Presets() {
    static const std::vector<Preset> presets{
        { "OpenAI", "https://api.openai.com/v1", true },
        { "Google Gemini", "https://generativelanguage.googleapis.com/v1beta/openai", true },
        { "Mistral", "https://api.mistral.ai/v1", true },
        { "Groq", "https://api.groq.com/openai/v1", true },
        { "OpenRouter", "https://openrouter.ai/api/v1", true },
        { "Ollama", "http://localhost:11434/v1", false },
        { "LM Studio", "http://localhost:1234/v1", false },
        { "Custom", "", true },
    };
    return presets;
}

const ApiProtocol::Preset* ApiProtocol::FindPreset(const std::string& a_name) {
    for (auto& p : Presets())
        if (p.name == a_name) return &p;
    return nullptr;
}

json ApiProtocol::BuildRequest(const std::string& a_model, const std::vector<Turn>& a_turns, const std::vector<ToolSpec>& a_tools, bool a_vision,
    const json& a_extra) {
    json body;
    body["model"] = a_model;
    json messages = json::array();
    for (const auto& t : a_turns) {
        json m{ { "role", t.role } };
        if (t.role == "assistant" && t.toolCalls.is_array() && !t.toolCalls.empty()) {
            m["content"] = t.text.empty() ? json(nullptr) : json(t.text);
            m["tool_calls"] = t.toolCalls;
        } else if (t.role == "tool") {
            m["tool_call_id"] = t.toolCallId;
            m["content"] = t.text;
        } else if (!t.imageDataUrl.empty() && a_vision) {
            m["content"] = json::array({ { { "type", "text" }, { "text", t.text } },
                { { "type", "image_url" }, { "image_url", { { "url", t.imageDataUrl } } } } });
        } else {
            m["content"] = t.text;
        }
        messages.push_back(std::move(m));
    }
    body["messages"] = std::move(messages);
    if (!a_tools.empty()) {
        json tools = json::array();
        for (const auto& t : a_tools) {
            json schema = t.schema.is_object() ? t.schema : json{ { "type", "object" }, { "properties", json::object() } };
            tools.push_back({ { "type", "function" },
                { "function", { { "name", t.name }, { "description", t.description }, { "parameters", std::move(schema) } } } });
        }
        body["tools"] = std::move(tools);
    }
    if (a_extra.is_object())
        for (const auto& [k, v] : a_extra.items()) body[k] = v;
    return body;
}

std::optional<ApiProtocol::Reply> ApiProtocol::ParseReply(const std::string& a_body, std::string& a_error) {
    json j;
    try {
        j = json::parse(a_body);
    } catch (const std::exception&) {
        a_error = "The AI sent an answer Sage could not read.";
        return std::nullopt;
    }
    if (!j.is_object() || !j.contains("choices") || !j["choices"].is_array() || j["choices"].empty() ||
        !j["choices"][0].is_object() || !j["choices"][0].contains("message") || !j["choices"][0]["message"].is_object()) {
        a_error = j.is_object() && j.contains("error") ? ProviderMessage(a_body) : std::string("The AI sent an empty answer.");
        return std::nullopt;
    }
    const json& msg = j["choices"][0]["message"];
    Reply r;
    if (msg.contains("content") && msg["content"].is_string()) r.text = msg["content"].get<std::string>();
    if (msg.contains("tool_calls") && msg["tool_calls"].is_array() && !msg["tool_calls"].empty()) {
        r.assistantToolCalls = json::array();
        int n = 0;
        for (const auto& c : msg["tool_calls"]) {
            if (!c.is_object()) continue;
            Reply::Call call;
            call.id = c.contains("id") && c["id"].is_string() && !c["id"].get<std::string>().empty() ? c["id"].get<std::string>()
                                                                                                         : "call_sage_" + std::to_string(++n);
            const json fn = c.contains("function") && c["function"].is_object() ? c["function"] : json::object();
            call.name = fn.contains("name") && fn["name"].is_string() ? fn["name"].get<std::string>() : std::string();
            call.args = json::object();
            if (fn.contains("arguments")) {
                const auto& a = fn["arguments"];
                if (a.is_object()) {
                    call.args = a;
                } else if (a.is_string()) {
                    const auto s = a.get<std::string>();
                    if (s.empty()) {
                        call.args = json::object();
                    } else {
                        try {
                            json parsed = json::parse(s);
                            if (parsed.is_object()) call.args = std::move(parsed);
                            else call.argsValid = false;
                        } catch (...) {
                            call.argsValid = false;
                        }
                    }
                } else if (!a.is_null()) {
                    call.argsValid = false;
                }
            }
            json stored = c;
            stored["id"] = call.id;
            if (!stored.contains("type")) stored["type"] = "function";
            if (stored.contains("function") && stored["function"].is_object() && stored["function"].contains("arguments") &&
                !stored["function"]["arguments"].is_string())
                stored["function"]["arguments"] = stored["function"]["arguments"].dump();
            r.assistantToolCalls.push_back(std::move(stored));
            r.calls.push_back(std::move(call));
        }
    }
    return r;
}

std::string ApiProtocol::ErrorText(int a_status, const std::string& a_body, const std::string& a_provider) {
    const std::string who = a_provider.empty() ? std::string("The AI service") : a_provider;
    switch (a_status) {
    case 401:
    case 403:
        return who + " refused the API key. Check the key in Settings > AI (and that your account has access).";
    case 404:
        return who + " does not know this model, or the address is wrong. Check the model name and address in Settings > AI.";
    case 429:
        return who + " says you are sending too many requests or your quota is used up. Please wait a moment, or check your plan.";
    default:
        break;
    }
    if (a_status >= 500) return who + " is having trouble right now (error " + std::to_string(a_status) + "). Try again in a moment.";
    return who + " returned an error (" + std::to_string(a_status) + "): " + ProviderMessage(a_body);
}

bool ApiProtocol::IsToolRejection(int a_status, const std::string& a_body) {
    if (a_status != 400) return false;
    const std::string b = Lower(a_body);
    return b.find("tool") != std::string::npos || b.find("function") != std::string::npos;
}

std::vector<ApiProtocol::Turn> ApiProtocol::Trim(const std::vector<Turn>& a_history, std::size_t a_budgetChars) {
    std::vector<Turn> out;
    std::size_t start = 0;
    std::size_t used = 0;
    if (!a_history.empty() && a_history.front().role == "system") {
        out.push_back(a_history.front());
        used += SizeOf(a_history.front());
        start = 1;
    }
    // Split the rest into exchanges, each starting at a user turn (a leading non-user run is its own block).
    std::vector<std::pair<std::size_t, std::size_t>> blocks;   // [begin, end)
    for (std::size_t i = start; i < a_history.size(); ++i) {
        if (blocks.empty() || a_history[i].role == "user") blocks.push_back({ i, i + 1 });
        else blocks.back().second = i + 1;
    }
    // Take blocks from the newest back while they fit; the newest is always taken.
    std::size_t firstKept = blocks.size();
    for (std::size_t b = blocks.size(); b-- > 0;) {
        std::size_t size = 0;
        for (std::size_t i = blocks[b].first; i < blocks[b].second; ++i) size += SizeOf(a_history[i]);
        if (b != blocks.size() - 1 && used + size > a_budgetChars) break;
        used += size;
        firstKept = b;
    }
    for (std::size_t b = firstKept; b < blocks.size(); ++b)
        for (std::size_t i = blocks[b].first; i < blocks[b].second; ++i) out.push_back(a_history[i]);
    return out;
}

std::string ApiProtocol::Clip(const std::string& a_text, std::size_t a_max) {
    if (a_text.size() <= a_max) return a_text;
    std::size_t cut = a_max;
    while (cut > 0 && (static_cast<unsigned char>(a_text[cut]) & 0xC0) == 0x80) --cut;   // do not split a UTF-8 character
    return a_text.substr(0, cut) + "... [cut]";
}

bool ApiProtocol::PromisesAction(const std::string& a_text) {
    const std::string t = Lower(a_text);
    static const char* kPhrases[] = {
        "i will now", "i'll now", "let me ", "i am now", "i'm now", "i am going to", "i'm going to", "i will scan", "i will check",
        "i will retrieve", "i will look", "i will search", "i will learn", "i will teach", "i will add", "i will run", "i will grant",
        "i will give", "i will start", "i will first", "i will use", "i'll scan", "i'll check", "i'll look", "i'll search",
        "i'll add", "i'll run", "i'll give", "i'll start", "scanning", "retrieving", "one moment", "please wait", "allow me a moment",
        "[scan", "[check", "[search", "[retriev", "re-scan", "rescan", "have scanned", "i scanned", "have checked", "je vais ", "laissez-moi", "un instant", "je v\xc3\xa9rifie", "je regarde",
    };
    for (const char* p : kPhrases)
        if (t.find(p) != std::string::npos) return true;
    return false;
}

std::string ApiProtocol::StripEcho(const std::string& a_text) {
    std::string t = a_text;
    for (;;) {
        std::size_t i = 0;
        while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
        if (t.compare(i, 9, "[Context:") == 0 || t.compare(i, 7, "[Typed]") == 0 || t.compare(i, 8, "[Spoken]") == 0) {
            const auto close = t.find(']', i);
            if (close == std::string::npos) return {};
            t.erase(0, close + 1);
            continue;
        }
        t.erase(0, i);
        return t;
    }
}

std::string ApiProtocol::WithoutContext(const std::string& a_userText) {
    if (a_userText.rfind("[Context:", 0) != 0) return a_userText;
    const auto nl = a_userText.find('\n');
    return nl == std::string::npos ? a_userText : a_userText.substr(nl + 1);
}

bool ApiProtocol::AsksAboutGame(const std::string& a_userText) {
    std::string t = Lower(WithoutContext(a_userText));
    static const char* kWords[] = {
        "inventory", "spell", "tome", "book", "item", "gold", "septim", "potion", "weapon", "armor", "armour", "gear", "equip",
        "quest", "objective", "skill", "perk", "level", "health", "magicka", "stamina", "where am i", "where is", "weather",
        "follower", "enemy", "enemies", "learn", "give me", "add ", "carry", "shout", "power", "faction", "guild", "effect",
        "inventaire", "sort", "livre", "objet", "quête", "quete", "compétence", "competence", "donne", "apprend", "où suis", "ou suis",
    };
    for (const char* w : kWords)
        if (t.find(w) != std::string::npos) return true;
    return false;
}

std::string ApiProtocol::ToolNudge() {
    return "[Sage] You answered without calling a tool, so your answer is a guess. Call the tool that gives the real data now "
           "(get_inventory for items and spell tomes, get_spells for known spells, get_player_status for stats and effects, "
           "get_location for the place, get_quests for quests, run_console_command to do what was asked). "
           "Do not apologize and do not answer yet: call the tool.";
}
