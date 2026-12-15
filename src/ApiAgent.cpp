#include "ApiAgent.h"
#include "BuiltinServer.h"
#include "Chat.h"
#include "Config.h"
#include "GameTools.h"
#include "Persona.h"
#include "SecretStore.h"

namespace {
    constexpr int kMaxToolRounds = 8;
    constexpr std::size_t kHistoryBudget = 24000;

    std::filesystem::path HistoryPath() { return Config::SageFolder() / "api_conversation.json"; }

    std::string Readable(std::string a_toolName) {
        std::replace(a_toolName.begin(), a_toolName.end(), '_', ' ');
        return a_toolName;
    }
}

ApiAgent::Endpoint ApiAgent::ResolveEndpoint(bool a_start) {
    const auto cfg = Config::Snapshot();
    Endpoint e;
    if (cfg.engine == Engine::Builtin) {
        auto& server = BuiltinServer::Get();
        e.builtin = true;
        e.provider = "Built-in AI";
        e.model = server.ModelName();
        e.identity = "a small AI model running on this PC (" + (e.model.empty() ? std::string("built-in") : e.model) + ")";
        e.extra = { { "chat_template_kwargs", { { "enable_thinking", false } } } };
        e.timeoutSec = 300;
        e.historyBudget = 8000;    // the small model has a 16k-token window: persona + tools + history must fit
        e.toolResultMax = 3000;
        e.small = true;
        if (!server.Installed()) {
            e.problem = "The Built-in AI is not installed. Download the optional file \"Sage - Built-in AI\" from the Sage page on Nexus.";
            return e;
        }
        if (a_start) {
            const auto base = server.EnsureRunning(180);
            if (base.empty()) e.problem = server.LastError().empty() ? std::string("The Built-in AI did not start.") : server.LastError();
            else e.url = base + "/chat/completions";
        }
        return e;
    }
    e.provider = cfg.apiProvider.empty() ? std::string("Custom") : cfg.apiProvider;
    e.model = cfg.apiModel;
    const auto* preset = ApiProtocol::FindPreset(e.provider);
    std::string base = cfg.apiBaseUrl.empty() && preset ? preset->baseUrl : cfg.apiBaseUrl;
    while (!base.empty() && (base.back() == '/' || base.back() == ' ')) base.pop_back();
    e.url = base.empty() ? std::string() : base + "/chat/completions";
    e.key = SecretStore::Unprotect(cfg.apiKeyProtected);
    const bool needsKey = preset ? preset->needsKey && preset->name != "Custom" : false;
    e.identity = "the AI model " + e.model + " from " + e.provider;
    e.small = cfg.apiSmallModel;
    if (base.empty()) e.problem = "Set the AI address in Settings > AI (or pick a provider).";
    else if (e.model.empty()) e.problem = "Type a model name in Settings > AI (for example gpt-4.1-mini, gemini-2.5-flash or llama3.1).";
    else if (needsKey && e.key.empty()) e.problem = "Add your " + e.provider + " API key in Settings > AI.";
    return e;
}

std::string ApiAgent::Describe() {
    const auto e = ResolveEndpoint(false);
    if (e.builtin) {
        const char* state = "";
        switch (BuiltinServer::Get().GetState()) {
        case BuiltinServer::State::Loading: state = " - loading..."; break;
        case BuiltinServer::State::Ready: state = " - running"; break;
        case BuiltinServer::State::Failed: state = " - stopped after an error"; break;
        default: state = " - starts with your first question"; break;
        }
        return e.problem.empty() ? "Built-in AI: " + e.model + state : e.problem;
    }
    return "Any AI: " + e.provider + (e.model.empty() ? std::string() : " / " + e.model) + (e.problem.empty() ? "" : " (" + e.problem + ")");
}

void ApiAgent::Warmup() {
    if (Config::Snapshot().engine != Engine::Builtin || !BuiltinServer::Get().Installed()) return;
    std::thread([] { BuiltinServer::Get().EnsureRunning(180); }).detach();
}

void ApiAgent::Init() {
    std::call_once(_initOnce, [this] {
        LoadHistory();
        std::thread([this] { Worker(); }).detach();
    });
}

void ApiAgent::Ask(std::string a_text, bool a_voice) {
    while (!a_text.empty() && std::isspace(static_cast<unsigned char>(a_text.back()))) a_text.pop_back();
    if (a_text.empty()) return;
    Chat::Get().Add(Chat::Role::Player, a_text, a_voice);
    std::lock_guard l(_lock);
    _queue.push_back({ std::move(a_text), a_voice });
    _cv.notify_all();
}

void ApiAgent::Narrate(std::string a_request) {
    std::lock_guard l(_lock);
    if (_busy || !_queue.empty()) return;   // the player's questions come first
    _queue.push_back({ std::move(a_request), false });
    _cv.notify_all();
}

void ApiAgent::Stop() {
    if (!_busy) return;
    ++_generation;
    _http.Cancel();
    if (BuiltinServer::Get().GetState() == BuiltinServer::State::Loading) BuiltinServer::Get().Stop();
    Chat::Get().Add(Chat::Role::System, "Stopped.");
    FinishTurn();
}

void ApiAgent::NewConversation() {
    {
        std::lock_guard l(_lock);
        _queue.clear();
    }
    ++_generation;
    _http.Cancel();
    {
        std::lock_guard l(_histLock);
        _history.clear();
    }
    std::error_code ec;
    std::filesystem::remove(HistoryPath(), ec);
    Chat::Get().Clear();
    FinishTurn();
    Chat::Get().Add(Chat::Role::System, "New conversation started.");
}

void ApiAgent::Restart() {
    std::lock_guard l(_histLock);
    _noToolsModel.clear();   // settings may have changed: give tools another chance
}

void ApiAgent::Deactivate() {
    {
        std::lock_guard l(_lock);
        _queue.clear();
    }
    ++_generation;
    _http.Cancel();
    if (_busy) FinishTurn();
}

void ApiAgent::Shutdown() {
    _quit = true;
    ++_generation;
    _http.Cancel();
    _cv.notify_all();
}

void ApiAgent::FinishTurn() {
    _busy = false;
    Chat::Get().SetStatus("");
    _cv.notify_all();
}

void ApiAgent::Worker() {
    while (!_quit) {
        Pending item;
        std::uint64_t generation = 0;
        {
            std::unique_lock l(_lock);
            _cv.wait(l, [&] { return _quit || (!_queue.empty() && !_busy); });
            if (_quit) return;
            item = std::move(_queue.front());
            _queue.pop_front();
            _busy = true;
            generation = _generation;
        }
        Chat::Get().SetStatus("Thinking...");
        try {
            RunTurn(item, generation);
        } catch (const std::exception& ex) {
            logger::error("ApiAgent: {}", ex.what());
            if (!Cancelled(generation)) Chat::Get().Add(Chat::Role::System, "Something went wrong while talking to the AI (see Sage.log).");
        }
        if (!Cancelled(generation)) FinishTurn();
    }
}

void ApiAgent::RunTurn(const Pending& a_item, std::uint64_t a_generation) {
    const auto cfg = Config::Snapshot();
    if (cfg.engine == Engine::Builtin && BuiltinServer::Get().GetState() != BuiltinServer::State::Ready)
        Chat::Get().SetStatus("Loading the built-in AI (first time can take a minute)...");
    const Endpoint ep = ResolveEndpoint(true);
    if (Cancelled(a_generation)) return;
    if (!ep.problem.empty()) {
        Chat::Get().Add(Chat::Role::System, ep.problem);
        return;
    }

    const std::string context = GameTools::ContextSnapshot();   // also refreshes the character name for the bio
    // Rebuilt every turn: persona and bio changes apply at once.
    const std::string system = ep.small ? cfg.SystemPromptSmall(ep.identity) : cfg.SystemPrompt(ep.identity);
    if (Cancelled(a_generation)) return;

    const std::string modelKey = ep.provider + "|" + ep.model;
    bool useTools = cfg.apiTools;
    std::size_t turnStart = 0;
    {
        std::lock_guard l(_histLock);
        if (_noToolsModel == modelKey) useTools = false;
        _history.push_back({ "user", std::format("[Context: {}]\n[{}] {}", context, a_item.voice ? "Spoken" : "Typed", a_item.text) });
        turnStart = _history.size();   // everything after the question is this turn's tool traffic
    }

    std::vector<ApiProtocol::ToolSpec> tools;
    for (const auto& t : GameTools::All()) {
        if (t.name == "look_at_screen" && (!cfg.allowScreenshots || !cfg.apiVision || cfg.engine == Engine::Builtin)) continue;
        // Small models choose better from fewer tools: leave out the expert ones.
        if (ep.small && (t.name == "read_mod_settings" || t.name == "find_global_variables" || t.name == "list_installed_mods" ||
                            t.name == "get_actor_values"))
            continue;
        tools.push_back({ t.name, t.description, t.inputSchema });
    }

    bool retried429 = false;
    bool forceTool = false;        // small models: the last reply only promised an action, insist on a tool call
    bool forcedOnce = false;
    bool ranCommand = false;       // a console command was run this turn (never force a second round of commands)
    std::string promised;          // the promise we asked again about (shown if the server refuses to force a tool)
    const bool narrating = a_item.text.rfind("[Narrate]", 0) == 0 || a_item.text.rfind("[Decision]", 0) == 0;
    for (int round = 0; round < kMaxToolRounds;) {
        std::vector<ApiProtocol::Turn> turns{ { "system", system } };
        {
            std::lock_guard l(_histLock);
            turns.insert(turns.end(), _history.begin(), _history.end());
        }
        turns = ApiProtocol::Trim(turns, ep.historyBudget);
        if (ep.small) {
            // Only the newest question keeps its [Context] line: small models copy old ones into their answers.
            std::size_t lastUser = turns.size();
            for (std::size_t i = turns.size(); i-- > 0;)
                if (turns[i].role == "user") {
                    lastUser = i;
                    break;
                }
            for (std::size_t i = 0; i < lastUser; ++i)
                if (turns[i].role == "user") turns[i].text = ApiProtocol::WithoutContext(turns[i].text);
        }
        const bool vision = cfg.apiVision && !ep.builtin;
        nlohmann::json extra = ep.extra.is_object() ? ep.extra : nlohmann::json::object();
        const bool forcedNow = forceTool;
        if (forceTool) extra["tool_choice"] = "required";
        forceTool = false;
        const std::string body = ApiProtocol::BuildRequest(ep.model, turns, useTools ? tools : std::vector<ApiProtocol::ToolSpec>{}, vision, extra).dump(
            -1, ' ', false, nlohmann::json::error_handler_t::replace);

        const auto res = _http.PostJson(ep.url, body, ep.key, ep.timeoutSec);
        if (Cancelled(a_generation)) {
            Compact(turnStart);
            return;
        }
        if (!res.error.empty()) {
            Chat::Get().Add(Chat::Role::System, res.error);
            Compact(turnStart);
            return;
        }
        if (res.status == 429 && !retried429) {
            retried429 = true;
            const int wait = std::clamp(res.retryAfterSec, 1, 10);
            Chat::Get().SetStatus(std::format("The AI is busy, retrying in {} s...", wait));
            for (int i = 0; i < wait * 10 && !Cancelled(a_generation); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (Cancelled(a_generation)) {
                Compact(turnStart);
                return;
            }
            Chat::Get().SetStatus("Thinking...");
            continue;
        }
        if (forcedNow && res.status == 400) {
            // This server does not accept tool_choice "required": keep the answer we had.
            logger::info("ApiAgent: {} refused tool_choice=required ({})", ep.provider, ApiProtocol::Clip(res.body, 200));
            const std::string answer = promised.empty() ? std::string("...") : promised;
            {
                std::lock_guard l(_histLock);
                _history.push_back({ "assistant", answer });
            }
            Compact(turnStart);
            Chat::Get().Add(Chat::Role::Sage, answer);
            if (onAnswer) onAnswer(answer);
            return;
        }
        if (useTools && ApiProtocol::IsToolRejection(res.status, res.body)) {
            useTools = false;
            {
                std::lock_guard l(_histLock);
                _noToolsModel = modelKey;
            }
            Chat::Get().Add(Chat::Role::System, "This model cannot use Sage's game tools, so it only sees the situation summary. "
                                                "For full answers, pick a model that supports tools (function calling).");
            continue;
        }
        if (res.status != 200) {
            logger::warn("ApiAgent: HTTP {} from {}: {}", res.status, ep.provider, ApiProtocol::Clip(res.body, 500));
            Chat::Get().Add(Chat::Role::System, ApiProtocol::ErrorText(res.status, res.body, ep.provider));
            Compact(turnStart);
            return;
        }

        std::string parseError;
        const auto reply = ApiProtocol::ParseReply(res.body, parseError);
        if (!reply) {
            logger::warn("ApiAgent: unreadable reply: {}", ApiProtocol::Clip(res.body, 500));
            Chat::Get().Add(Chat::Role::System, parseError);
            Compact(turnStart);
            return;
        }

        if (reply->calls.empty()) {
            std::string text = ep.small ? ApiProtocol::StripEcho(reply->text) : reply->text;
            if (ep.small && useTools && !narrating && !forcedOnce && !ranCommand && ApiProtocol::PromisesAction(text)) {
                // It said it would do something but did not call a tool: ask again, this time a tool call is required.
                logger::info("ApiAgent: the model only promised an action, asking again with a required tool call: {}", ApiProtocol::Clip(text, 200));
                forcedOnce = true;
                forceTool = true;
                promised = text;
                continue;
            }
            const std::string answer = text.empty() ? std::string("...") : text;
            {
                std::lock_guard l(_histLock);
                _history.push_back({ "assistant", answer });
            }
            Compact(turnStart);
            Chat::Get().Add(Chat::Role::Sage, answer);
            if (onAnswer) onAnswer(answer);
            return;
        }

        // The model asked for game tools: run them here and send the results back.
        ApiProtocol::Turn ask{ "assistant", reply->text };
        ask.toolCalls = reply->assistantToolCalls;
        std::vector<ApiProtocol::Turn> results;
        std::vector<ApiProtocol::Turn> pictures;
        for (const auto& call : reply->calls) {
            if (Cancelled(a_generation)) break;
            if (call.name == "run_console_command") ranCommand = true;
            Chat::Get().SetStatus("Analyzing: " + Readable(call.name) + "...");
            ApiProtocol::Turn out{ "tool", "" };
            out.toolCallId = call.id;
            const auto* tool = GameTools::Find(call.name);
            if (!tool) {
                out.text = "Error: there is no tool named " + call.name + ".";
            } else if (!call.argsValid) {
                out.text = "Error: the arguments were not valid JSON. Call the tool again with a JSON object.";
            } else {
                const auto r = tool->run(call.args);
                out.text = ApiProtocol::Clip(r.isError ? "Error: " + r.text : r.text, ep.toolResultMax);
                if (!r.imageBase64.empty() && cfg.apiVision && !ep.builtin) {
                    ApiProtocol::Turn pic{ "user", "Screenshot from " + call.name + " (the player's screen right now)." };
                    pic.imageDataUrl = "data:" + (r.imageMime.empty() ? std::string("image/jpeg") : r.imageMime) + ";base64," + r.imageBase64;
                    pictures.push_back(std::move(pic));
                }
            }
            results.push_back(std::move(out));
        }
        if (Cancelled(a_generation)) {
            Compact(turnStart);
            return;
        }
        {
            std::lock_guard l(_histLock);
            _history.push_back(std::move(ask));
            for (auto& r : results) _history.push_back(std::move(r));
            for (auto& p : pictures) _history.push_back(std::move(p));
        }
        Chat::Get().SetStatus("Thinking...");
        ++round;
    }
    Chat::Get().Add(Chat::Role::System, "The AI kept asking for more game data without answering. Try a more specific question.");
    Compact(turnStart);
}

void ApiAgent::Compact(std::size_t a_keepUntil) {
    // Keep only text turns in memory: the question and, if there is one, the final answer.
    {
        std::lock_guard l(_histLock);
        if (a_keepUntil > _history.size()) a_keepUntil = _history.size();
        std::optional<ApiProtocol::Turn> answer;
        if (_history.size() > a_keepUntil && _history.back().role == "assistant" && !_history.back().toolCalls.is_array())
            answer = _history.back();
        _history.resize(a_keepUntil);
        if (answer) _history.push_back(std::move(*answer));
        auto trimmed = ApiProtocol::Trim(_history, kHistoryBudget * 4);   // the file keeps a bit more than one request sends
        _history = std::move(trimmed);
    }
    SaveHistory();
}

void ApiAgent::LoadHistory() {
    std::ifstream in(HistoryPath(), std::ios::binary);
    if (!in) return;
    try {
        const auto j = nlohmann::json::parse(in);
        std::lock_guard l(_histLock);
        _history.clear();
        for (const auto& t : j) {
            if (!t.is_object() || !t.contains("role") || !t.contains("text")) continue;
            const auto role = t["role"].get<std::string>();
            if (role != "user" && role != "assistant") continue;
            _history.push_back({ role, t["text"].get<std::string>() });
        }
    } catch (const std::exception& ex) {
        logger::warn("ApiAgent: could not read {}: {}", HistoryPath().string(), ex.what());
    }
}

void ApiAgent::SaveHistory() {
    nlohmann::json j = nlohmann::json::array();
    {
        std::lock_guard l(_histLock);
        for (const auto& t : _history)
            if ((t.role == "user" || t.role == "assistant") && !t.toolCalls.is_array() && t.imageDataUrl.empty())
                j.push_back({ { "role", t.role }, { "text", t.text } });
    }
    std::ofstream out(HistoryPath(), std::ios::binary | std::ios::trunc);
    out << j.dump(1, ' ', false, nlohmann::json::error_handler_t::replace);
}

std::string ApiAgent::TestConnection() {
    const Endpoint ep = ResolveEndpoint(true);
    if (!ep.problem.empty()) return ep.problem;
    HttpCall http;
    const auto body = ApiProtocol::BuildRequest(ep.model, { { "user", "Reply with the single word OK." } }, {}, false, ep.extra).dump();
    const auto res = http.PostJson(ep.url, body, ep.key, ep.builtin ? 300 : 60);
    if (!res.error.empty()) return res.error;
    if (res.status != 200) return ApiProtocol::ErrorText(res.status, res.body, ep.provider);
    std::string err;
    const auto reply = ApiProtocol::ParseReply(res.body, err);
    if (!reply) return err;
    return "Connected to " + ep.provider + " (" + ep.model + "). It said: " + ApiProtocol::Clip(reply->text, 80);
}
