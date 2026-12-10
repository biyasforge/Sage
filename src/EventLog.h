#pragma once

// Remembers recent things that happened to the player (fights, kills, level-ups, places,
// learned spells, items received) so Sage can answer "what just happened?".
class EventLog :
    public RE::BSTEventSink<RE::TESCombatEvent>,
    public RE::BSTEventSink<RE::TESDeathEvent>,
    public RE::BSTEventSink<RE::TESActorLocationChangeEvent>,
    public RE::BSTEventSink<RE::TESContainerChangedEvent>,
    public RE::BSTEventSink<RE::LevelIncrease::Event>,
    public RE::BSTEventSink<RE::SkillIncrease::Event>,
    public RE::BSTEventSink<RE::SpellsLearned::Event>,
    public RE::BSTEventSink<RE::TESEnterBleedoutEvent>
{
public:
    struct Entry {
        std::string gameTime;   // "Day 12, 14:05"
        std::string text;
    };

    static EventLog& Get() {
        static EventLog e;
        return e;
    }

    void Register();
    void Clear();
    void Add(std::string a_text);                 // game thread
    std::vector<Entry> Recent(std::size_t a_max);  // any thread

    static std::string GameTimeString();

    RE::BSEventNotifyControl ProcessEvent(const RE::TESCombatEvent* a_event, RE::BSTEventSource<RE::TESCombatEvent>*) override;
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override;
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActorLocationChangeEvent* a_event, RE::BSTEventSource<RE::TESActorLocationChangeEvent>*) override;
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override;
    RE::BSEventNotifyControl ProcessEvent(const RE::LevelIncrease::Event* a_event, RE::BSTEventSource<RE::LevelIncrease::Event>*) override;
    RE::BSEventNotifyControl ProcessEvent(const RE::SkillIncrease::Event* a_event, RE::BSTEventSource<RE::SkillIncrease::Event>*) override;
    RE::BSEventNotifyControl ProcessEvent(const RE::SpellsLearned::Event* a_event, RE::BSTEventSource<RE::SpellsLearned::Event>*) override;
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEnterBleedoutEvent* a_event, RE::BSTEventSource<RE::TESEnterBleedoutEvent>*) override;

private:
    std::mutex _lock;
    std::deque<Entry> _entries;
    static constexpr std::size_t kMax = 150;
};
