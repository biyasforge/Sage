#include "EventLog.h"
#include "Narrator.h"

namespace {
    using Ctl = RE::BSEventNotifyControl;

    RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

    std::string NameOf(RE::TESObjectREFR* a_ref) {
        if (!a_ref) return "someone";
        const char* n = a_ref->GetDisplayFullName();
        if (n && *n) return n;
        if (auto* base = a_ref->GetBaseObject()) {
            n = base->GetName();
            if (n && *n) return n;
        }
        return std::format("an unnamed being ({:08X})", a_ref->GetFormID());
    }

    std::string AVName(RE::ActorValue a_av) {
        if (auto* info = RE::ActorValueList::GetActorValueInfo(a_av)) {
            const char* n = info->GetFullName();
            if (n && *n) return n;
        }
        const char* n = RE::ActorValueList::GetActorValueName(a_av);
        return n ? n : "a skill";
    }

    // Item pickups come in bursts (looting a chest): merge repeats of the same item.
    struct PickupMerge {
        RE::FormID item = 0;
        std::int32_t count = 0;
        std::chrono::steady_clock::time_point when{};
    } g_lastPickup;
}

std::string EventLog::GameTimeString() {
    auto* cal = RE::Calendar::GetSingleton();
    if (!cal) return {};
    const float hour = cal->GetHour();
    const int h = static_cast<int>(hour);
    const int m = static_cast<int>((hour - static_cast<float>(h)) * 60.0f);
    return std::format("Day {}, {:02}:{:02}", static_cast<int>(cal->GetDaysPassed()) + 1, h, m);
}

void EventLog::Register() {
    if (auto* src = RE::ScriptEventSourceHolder::GetSingleton()) {
        src->AddEventSink<RE::TESCombatEvent>(this);
        src->AddEventSink<RE::TESDeathEvent>(this);
        src->AddEventSink<RE::TESActorLocationChangeEvent>(this);
        src->AddEventSink<RE::TESContainerChangedEvent>(this);
        src->AddEventSink<RE::TESEnterBleedoutEvent>(this);
    }
    if (auto* s = RE::LevelIncrease::GetEventSource()) s->AddEventSink(this);
    if (auto* s = RE::SkillIncrease::GetEventSource()) s->AddEventSink(this);
    if (auto* s = RE::SpellsLearned::GetEventSource()) s->AddEventSink(this);
    logger::info("EventLog: listening for game events");
}

void EventLog::Clear() {
    std::lock_guard l(_lock);
    _entries.clear();
}

void EventLog::Add(std::string a_text) {
    Entry e{ GameTimeString(), std::move(a_text) };
    std::lock_guard l(_lock);
    _entries.push_back(std::move(e));
    while (_entries.size() > kMax) _entries.pop_front();
}

std::vector<EventLog::Entry> EventLog::Recent(std::size_t a_max) {
    std::lock_guard l(_lock);
    const std::size_t n = std::min(a_max, _entries.size());
    return { _entries.end() - static_cast<std::ptrdiff_t>(n), _entries.end() };
}

RE::BSEventNotifyControl EventLog::ProcessEvent(const RE::TESCombatEvent* a_event, RE::BSTEventSource<RE::TESCombatEvent>*) {
    if (!a_event) return Ctl::kContinue;
    auto* player = Player();
    auto* actor = a_event->actor.get();
    auto* target = a_event->targetActor.get();
    if (!player || !actor) return Ctl::kContinue;
    const auto state = a_event->newState.get();
    if (target == player && state == RE::ACTOR_COMBAT_STATE::kCombat)
    {
        Add(std::format("{} started fighting you", NameOf(actor)));
        Narrator::Notice(Narration::Kind::Fight, std::format("{} started fighting you", NameOf(actor)));
    }
    return Ctl::kContinue;
}

RE::BSEventNotifyControl EventLog::ProcessEvent(const RE::TESDeathEvent* a_event, RE::BSTEventSource<RE::TESDeathEvent>*) {
    if (!a_event || !a_event->dead) return Ctl::kContinue;
    auto* player = Player();
    auto* dying = a_event->actorDying.get();
    auto* killer = a_event->actorKiller.get();
    if (!player || !dying) return Ctl::kContinue;
    if (killer == player) {
        Add(std::format("You killed {}", NameOf(dying)));
        Narrator::Notice(Narration::Kind::Fight, std::format("You killed {}", NameOf(dying)));
    } else if (dying->GetPosition().GetDistance(player->GetPosition()) < 4000.0f) {
        if (killer)
            Add(std::format("{} was killed by {}", NameOf(dying), NameOf(killer)));
        else
            Add(std::format("{} died nearby", NameOf(dying)));
    }
    return Ctl::kContinue;
}

RE::BSEventNotifyControl EventLog::ProcessEvent(const RE::TESActorLocationChangeEvent* a_event, RE::BSTEventSource<RE::TESActorLocationChangeEvent>*) {
    if (!a_event || a_event->actor.get() != Player()) return Ctl::kContinue;
    if (a_event->newLoc) {
        const char* n = a_event->newLoc->GetFullName();
        if (n && *n) {
            Add(std::format("You entered {}", n));
            Narrator::Notice(Narration::Kind::Place, std::format("You entered {}", n));
        }
    }
    return Ctl::kContinue;
}

RE::BSEventNotifyControl EventLog::ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) {
    if (!a_event || a_event->newContainer != 0x14 || a_event->itemCount <= 0) return Ctl::kContinue;
    auto* form = RE::TESForm::LookupByID(a_event->baseObj);
    if (!form) return Ctl::kContinue;
    const char* n = form->GetName();
    if (!n || !*n) return Ctl::kContinue;

    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard l(_lock);
        if (g_lastPickup.item == a_event->baseObj && now - g_lastPickup.when < 3s && !_entries.empty()) {
            g_lastPickup.count += a_event->itemCount;
            g_lastPickup.when = now;
            _entries.back().text = std::format("You received {} x{}", n, g_lastPickup.count);
            return Ctl::kContinue;
        }
    }
    g_lastPickup = { a_event->baseObj, a_event->itemCount, now };
    Add(a_event->itemCount > 1 ? std::format("You received {} x{}", n, a_event->itemCount) : std::format("You received {}", n));
    return Ctl::kContinue;
}

RE::BSEventNotifyControl EventLog::ProcessEvent(const RE::LevelIncrease::Event* a_event, RE::BSTEventSource<RE::LevelIncrease::Event>*) {
    if (a_event) {
        Add(std::format("You reached level {}", a_event->newLevel));
        Narrator::Notice(Narration::Kind::Progress, std::format("You reached level {}", a_event->newLevel));
    }
    return Ctl::kContinue;
}

RE::BSEventNotifyControl EventLog::ProcessEvent(const RE::SkillIncrease::Event* a_event, RE::BSTEventSource<RE::SkillIncrease::Event>*) {
    if (!a_event) return Ctl::kContinue;
    int level = 0;
    if (auto* player = Player())
        level = static_cast<int>(player->AsActorValueOwner()->GetBaseActorValue(a_event->actorValue));
    Add(std::format("{} increased to {}", AVName(a_event->actorValue), level));
    return Ctl::kContinue;
}

RE::BSEventNotifyControl EventLog::ProcessEvent(const RE::SpellsLearned::Event*, RE::BSTEventSource<RE::SpellsLearned::Event>*) {
    Add("You learned a new spell");
    Narrator::Notice(Narration::Kind::Progress, "You learned a new spell");
    return Ctl::kContinue;
}

RE::BSEventNotifyControl EventLog::ProcessEvent(const RE::TESEnterBleedoutEvent* a_event, RE::BSTEventSource<RE::TESEnterBleedoutEvent>*) {
    if (!a_event || !a_event->actor) return Ctl::kContinue;
    auto* player = Player();
    if (a_event->actor.get() == player)
    {
        Add("You were knocked down (bleedout)");
        Narrator::Notice(Narration::Kind::Progress, "You were knocked down and are badly hurt");
    }
    else if (player && a_event->actor->GetPosition().GetDistance(player->GetPosition()) < 3000.0f)
        Add(std::format("{} was knocked down", NameOf(a_event->actor.get())));
    return Ctl::kContinue;
}
