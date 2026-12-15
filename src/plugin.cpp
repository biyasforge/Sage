/*
 * Sage - Copyright (C) 2026 BiyasForge
 *
 * This program is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A
 * PARTICULAR PURPOSE. See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program (LICENSE.txt). If not, see <https://www.gnu.org/licenses/>.
 *
 * Source code: https://github.com/biyasforge/Sage
 */

#include "Chat.h"
#include "Agent.h"
#include "Config.h"
#include "Dialogue.h"
#include "EventLog.h"
#include "GameTools.h"
#include "Input.h"
#include "McpServer.h"
#include "Narrator.h"
#include "Screenshot.h"
#include "UI.h"
#include "Voice.h"

namespace {
    void InitLogger() {
        auto path = SKSE::log::log_directory();
        if (!path) return;
        *path /= "Sage.log";
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
        auto log = std::make_shared<spdlog::logger>("Sage", std::move(sink));
        log->set_level(spdlog::level::info);
        log->flush_on(spdlog::level::info);
        spdlog::set_default_logger(std::move(log));
    }

    // Splits an answer into HUD-sized pieces at sentence or word boundaries (max 3 pieces).
    std::vector<std::string> HudPieces(const std::string& a_text, std::size_t a_max) {
        std::vector<std::string> out;
        std::string rest = a_text;
        std::replace(rest.begin(), rest.end(), '\n', ' ');
        while (!rest.empty() && out.size() < 3) {
            if (rest.size() <= a_max) {
                out.push_back(rest);
                break;
            }
            std::size_t cut = rest.rfind(". ", a_max);
            if (cut == std::string::npos || cut < a_max / 3) cut = rest.rfind(' ', a_max);
            if (cut == std::string::npos || cut == 0) cut = a_max;
            else if (rest[cut] == '.') ++cut;
            out.push_back(rest.substr(0, cut));
            rest.erase(0, cut);
            while (!rest.empty() && rest.front() == ' ') rest.erase(rest.begin());
        }
        if (!rest.empty() && out.size() == 3 && out.back().size() + 3 <= a_max + 3 && rest.size() > out.back().size())
            out.back() += "...";
        return out;
    }

    // Shows text on the HUD (top-left notifications) when the chat window is closed.
    void Hud(const std::string& a_text) {
        const auto& cfg = Config::Get();
        if (!cfg.hudAnswers || UI::IsWindowOpen() || a_text.empty()) return;
        auto pieces = HudPieces(a_text, static_cast<std::size_t>(cfg.hudMaxChars));
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([pieces = std::move(pieces)]() {
                for (auto& p : pieces) RE::SendHUDMessage::ShowHUDMessage(p.c_str(), nullptr, false);
            });
        }
    }

    void OnAnswer(const std::string& a_answer) {
        Hud(a_answer);
        Voice::Speak(a_answer);
    }

    void OnDataLoaded() {
        auto& cfg = Config::Get();
        cfg.Load();
        logger::info("Sage folder: {}", Config::SageFolder().string());

        Chat::Get().LoadHistory();
        EventLog::Get().Register();

        McpServer::Get().onToolCall = [](const std::string& a_tool) {
            std::string name = a_tool;
            std::replace(name.begin(), name.end(), '_', ' ');
            Chat::Get().SetStatus("Analyzing: " + name + "...");
        };
        McpServer::Get().Start();

        Agents::Init(OnAnswer);

        Voice::onTranscript = [](const std::string& a_text) {
            Hud("You: " + a_text);
            Narrator::PlayerSpoke();
            Agents::Current().Ask(a_text, true);
        };
        Chat::Get().onSystemMessage = [](const std::string& a_text) { Hud(Config::Snapshot().name + ": " + a_text); };
        Voice::onListenStart = [] { Hud(Config::Snapshot().name + " is listening..."); };
        Voice::Init();

        UI::Register();
        Input::Get().Register();
        Input::InstallTypingGuard();
        Narrator::Start();
        Dialogue::Start();
        logger::info("Sage ready");
    }

    void MessageHandler(SKSE::MessagingInterface::Message* a_msg) {
        switch (a_msg->type) {
        case SKSE::MessagingInterface::kDataLoaded:
            OnDataLoaded();
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            GameTools::SetGameLoaded(false);
            Config::SetPlayerName({});
            break;
        case SKSE::MessagingInterface::kNewGame:
        case SKSE::MessagingInterface::kPostLoadGame:
            GameTools::SetGameLoaded(true);
            if (auto* player = RE::PlayerCharacter::GetSingleton()) Config::SetPlayerName(player->GetName() ? player->GetName() : "");
            EventLog::Get().Clear();
            Narrator::Clear();
            Dialogue::Clear();
            EventLog::Get().Add(a_msg->type == SKSE::MessagingInterface::kNewGame ? "A new game started" : "A saved game was loaded");
            if (Config::Get().startWithGame) Agents::Current().Warmup();
            break;
        default:
            break;
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse) {
    InitLogger();
    SKSE::Init(a_skse);
    SKSE::AllocTrampoline(14);
    SKSE::GetMessagingInterface()->RegisterListener(MessageHandler);
    logger::info("Sage loaded");
    return true;
}
