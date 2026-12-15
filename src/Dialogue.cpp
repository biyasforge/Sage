#include "Dialogue.h"
#include "Agent.h"
#include "Config.h"
#include "GameTools.h"
#include "UI.h"
#include "Voice.h"

namespace {
    std::mutex g_lock;
    std::deque<std::string> g_lines;
    std::string g_lastSubtitle;
    std::string g_lastChosen;
    std::string g_lastChoiceKey;
    std::once_flag g_started;
    constexpr std::size_t kMaxLines = 40;

    std::string Str(const char* a_s) { return (a_s && *a_s) ? std::string(a_s) : std::string(); }

    std::string NameOf(RE::TESObjectREFR* a_ref) {
        if (!a_ref) return {};
        auto n = Str(a_ref->GetDisplayFullName());
        if (n.empty())
            if (auto* base = a_ref->GetBaseObject()) n = Str(base->GetName());
        return n;
    }

    void AddLine(std::string a_line) {
        std::lock_guard l(g_lock);
        if (!g_lines.empty() && g_lines.back() == a_line) return;
        g_lines.push_back(std::move(a_line));
        while (g_lines.size() > kMaxLines) g_lines.pop_front();
    }

    bool HasObjectives(RE::TESQuest* a_quest) {
        for (auto* o : a_quest->objectives)
            if (o) return true;
        return false;
    }

    // What the watcher sees on the game thread every half second.
    struct Tick {
        Dialogue::Snapshot snap;
        std::string subtitleSpeaker, subtitle, chosen;
    };

    Tick ReadTick() {
        Tick t;
        t.snap = Dialogue::Read();
        if (!t.snap.open) return t;
        if (auto* subs = RE::SubtitleManager::GetSingleton()) {
            RE::BSSpinLockGuard guard(subs->lock);
            for (auto& s : subs->subtitles) {
                if (!s.subtitle.c_str() || !*s.subtitle.c_str()) continue;
                auto ref = s.speaker.get();
                if (!ref || ref.get() != RE::MenuTopicManager::GetSingleton()->speaker.get().get()) continue;   // only the person we talk to
                t.subtitleSpeaker = NameOf(ref.get());
                t.subtitle = s.subtitle.c_str();
            }
        }
        if (auto* mtm = RE::MenuTopicManager::GetSingleton(); mtm && mtm->lastSelectedDialogue)
            t.chosen = Str(mtm->lastSelectedDialogue->topicText.c_str());
        return t;
    }

    std::optional<Tick> ReadTickOnGameThread() {
        auto task = std::make_shared<std::packaged_task<Tick()>>(ReadTick);
        auto future = task->get_future();
        auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) return std::nullopt;
        tasks->AddTask([task]() { (*task)(); });
        if (future.wait_for(2s) != std::future_status::ready) return std::nullopt;
        try {
            return future.get();
        } catch (...) {
            return std::nullopt;
        }
    }

    void Worker() {
        auto lastAsk = std::chrono::steady_clock::now() - 1h;
        for (;;) {
            std::this_thread::sleep_for(500ms);
            if (!GameTools::IsGameLoaded()) continue;
            const auto tick = ReadTickOnGameThread();   // the menu is checked on the game thread
            if (!tick) continue;
            if (!tick->snap.open) {
                std::lock_guard l(g_lock);
                g_lastChoiceKey.clear();   // a new conversation may show the same choice again
                continue;
            }
            if (!tick->subtitle.empty() && tick->subtitle != g_lastSubtitle) {
                g_lastSubtitle = tick->subtitle;
                AddLine((tick->subtitleSpeaker.empty() ? std::string("Someone") : tick->subtitleSpeaker) + ": " + tick->subtitle);
            }
            if (!tick->chosen.empty() && tick->chosen != g_lastChosen) {
                g_lastChosen = tick->chosen;
                AddLine("You: " + tick->chosen);
            }

            // Decision helper: only quest choices, only for characters with a bio, once per choice.
            const auto cfg = Config::Snapshot();
            if (!cfg.decisionHelper || !Character::IsQuestChoice(tick->snap.options)) continue;
            const auto key = Character::ChoiceKey(tick->snap.speaker, tick->snap.options);
            {
                std::lock_guard l(g_lock);
                if (key == g_lastChoiceKey) continue;
            }
            if (cfg.CurrentBio().empty()) continue;
            if (Agents::Current().Busy() || Voice::IsListening() || UI::IsTyping()) continue;   // try again next tick
            if (std::chrono::steady_clock::now() - lastAsk < 3s) continue;
            {
                std::lock_guard l(g_lock);
                g_lastChoiceKey = key;
            }
            lastAsk = std::chrono::steady_clock::now();
            const auto request = Character::DecisionRequest(tick->snap.speaker, tick->snap.options);
            logger::info("Decision helper: {}", request);
            Agents::Current().Narrate(request);
        }
    }
}

Dialogue::Snapshot Dialogue::Read() {
    Snapshot s;
    auto* ui = RE::UI::GetSingleton();
    auto* mtm = RE::MenuTopicManager::GetSingleton();
    if (!ui || !mtm || !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) return s;
    s.open = true;
    if (auto ref = mtm->speaker.get()) s.speaker = NameOf(ref.get());
    if (!mtm->dialogueList) return s;
    for (auto* d : *mtm->dialogueList) {
        if (!d) continue;
        Character::Option o;
        o.text = Str(d->topicText.c_str());
        if (o.text.empty()) continue;
        if (auto* q = d->parentQuest) {
            o.quest = Str(q->GetFullName());
            const int type = static_cast<int>(q->GetType());
            o.questChoice = Character::IsStoryQuestType(type) ||
                            (q->GetType() != RE::QUEST_DATA::Type::kMiscellaneous && HasObjectives(q) && !o.quest.empty());
        }
        s.options.push_back(std::move(o));
    }
    return s;
}

std::vector<std::string> Dialogue::RecentLines(std::size_t a_max) {
    std::lock_guard l(g_lock);
    const std::size_t n = std::min(a_max, g_lines.size());
    return std::vector<std::string>(g_lines.end() - static_cast<std::ptrdiff_t>(n), g_lines.end());
}

void Dialogue::Start() {
    std::call_once(g_started, [] { std::thread(Worker).detach(); });
}

void Dialogue::Clear() {
    std::lock_guard l(g_lock);
    g_lines.clear();
    g_lastChoiceKey.clear();
}
