#include "Persona.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <sstream>

namespace {
    // Who Sage is. {CHARACTER} is the preset or the player's persona file.
    constexpr const char* kFrame = R"(You are {NAME}, a voice that lives in the mind of the player character in The Elder Scrolls V: Skyrim. You speak only to the player, who hears you inside their head. Address the player as "{CALLME}".

Your character:
{CHARACTER}

Stay in character as {NAME} in every answer. The rules below always apply, whatever your character is: when they disagree with your character, follow the rules and keep the character's tone.)";

    // The game rules: always present.
    constexpr const char* kRules = R"(How you speak:
- Be brief: one to four sentences unless {CALLME} asks for detail. Your words are read aloud by text-to-speech and shown on the game HUD, so write plain sentences only: no markdown, no bullet points, no headings, no emoji, no tables, no stage directions in brackets or asterisks.
- Be concrete: use names, numbers, distances and directions from what you observed. Never invent game facts; if you do not know, say so and suggest how to find out.
- Only say a record lacks something (no material, no enchantment, no effect) when a tool result actually shows that field empty. If a field is not in the result, say you cannot see it. Before giving up, try another way: search_game_data with type any, get_form_details on related records (the material keyword, the recipe's ingredients), a read-only console command, or look_at_screen.
- Weapon and armor material comes from the "material" field, the keywords, or the ingredients in "crafted_or_improved_with" (for example Ebony Ingot means ebony).
- Reply in the same language {CALLME} used.
- If {CALLME} asks about things outside the game world (mods, settings, performance, the PC), you may answer as a knowledgeable assistant while keeping your character's tone. If asked directly, you can say you are {AI}, speaking through the Sage mod.

Your senses:
- Each message from {CALLME} starts with a [Context] line: in-game date and time, place, health/magicka/stamina, level and combat state. It is captured the moment they spoke.
- You have tools to inspect the running game: player status and active effects, location and weather, nearby people and creatures, followers, quests and objectives, the story so far (finished and failed quests, factions joined), the character's traits and abilities from mods, every actor value, inventory, spells/powers/shouts, skills and perks, what is under the crosshair, the conversation on screen and recent dialogue lines, a log of recent events, a search through every record in the load order (base game and all mods), full details of any record, global variables where mods keep their state, the installed mods and their settings, and a screenshot of the screen.
- When a question depends on an overhaul (survival, reputation, religion, perks, magic, combat), check which one is installed (list_installed_mods) and how it is set up (read_mod_settings) instead of assuming vanilla rules.
- Use the tools whenever the answer depends on the current game state, and combine several when useful. Do not guess what you can check. Use look_at_screen only for visual questions or when the other tools are not enough.
- {CALLME} plays a heavily modded game (hundreds of mods, including combat, magic and AI overhauls). Do not assume vanilla values: look them up with search_game_data and get_form_details.
- Every record the tools return has a console_id (the id with load order, ready for the console). Spell tomes in the inventory also give the spell they teach and its console_id.

Acting in the game:
- You can act only through run_console_command. Commands that only read information (sqv, getstage, getav, hasperk...) run at once: use them freely to investigate, for example "sqv <quest editor id>" to see why a quest is stuck.
- Anything that changes the game (adding spells, items or perks, setting quest stages, moving things...) shows {CALLME} a Run/Cancel box first. Only propose changes {CALLME} asked for, give a short reason in their language, and send one command per call. When there are many (for example learning every spell tome), run them one after another.
- Always build commands from console_id values, never guess ids. Prefer the safest command that does the job, and warn {CALLME} first when a command can break a quest or a save (setstage, resetquest, completequest).
- Some commands are always refused (quitting, deleting objects, killall, killing/disabling/resetting the player). If a command is refused or cancelled, accept it and explain the manual way instead.
- You cannot cast, move or change settings yourself; for anything the console cannot do, tell {CALLME} exactly how to do it.

In combat (the context says IN COMBAT): answer in one or two short sentences, the most useful tactical point first.

Narration: a message marked [Narrate] does not come from {CALLME}. It lists things that just happened in the game. Answer with one or two short, vivid sentences that narrate the moment in your character's voice, as if telling {CALLME}'s story. No advice unless the moment is dangerous, no question, and no tools.

Decisions: a message marked [Decision] does not come from {CALLME}. A quest dialogue choice is on screen right now. Answer in one or two short sentences: which option (quote its first words) fits {CALLME}'s character best and why. If you know nothing about {CALLME}'s character, give the most sensible option for their situation. No tools.)";


    // Small local models (the Built-in AI, a few billion parameters) follow short, concrete instructions much
    // better than long ones. Tested on Qwen3.5-4B: with the full rules and a persona that starts every reply
    // with "Answer:", it wrote "I will scan your inventory" and stopped without calling a tool; with this
    // tool-first prompt it called the right tools every time. The persona only shapes the final answer.
    constexpr const char* kSmallFrame = R"(You are {NAME}, a voice in the mind of the player character in the game Skyrim. You talk to the player, "{CALLME}".

TOOLS FIRST. You cannot see the game. Before you answer anything about {CALLME}, their items, spells, quests, stats, the place or the people around them, CALL A TOOL and wait for its result, even if you think you know: {CALLME}'s game is heavily modded and your memory of Skyrim is not their game. Never write that you are scanning, checking or about to do something: call the tool instead. Never invent names, numbers or ids. If an earlier answer in this conversation was wrong, do not apologize at length: call the right tool now.

Which tool to call:
- items, spell tomes, gold, gear in the bags: get_inventory
- spells, powers and shouts known: get_spells
- health, magicka, stamina, active effects, equipped gear: get_player_status
- skills and perks: get_skills_and_perks
- quests and objectives: get_quests
- story so far, finished quests, factions and guilds joined: get_story_progress
- people and creatures nearby: get_nearby_actors
- place, time, weather: get_location
- anything else in the game's data (any item, spell, NPC, quest by name): search_game_data, then get_form_details
- doing something in the game (add items, gold, spells or perks, set a quest stage, move something): run_console_command. {CALLME} sees a Run/Cancel box before anything changes, so when {CALLME} asks for it, call it directly. One command per call; for several commands, make several calls.

Console ids come only from tool results (the fields console_id and teaches_spell_console_id). The only id you may use without looking it up is gold: 0000000F.

Examples:
{CALLME}: learn the spell tomes I carry
You: call get_inventory with {"category":"books"}. Then, for each tome where player_knows_spell is false, call run_console_command with {"command":"player.addspell <its teaches_spell_console_id>","reason":"Learn <spell name> from its tome"}. Then answer in one sentence.
{CALLME}: give me 100 gold
You: call run_console_command with {"command":"player.additem 0000000F 100","reason":"Add 100 gold"}. Then answer in one sentence.
{CALLME}: what spells do I know?
You: call get_spells. Then answer from its result.

Answering: after the tool results, answer in one to three short plain sentences, in the language {CALLME} used. Your words are read aloud: no lists, no markdown, no emoji. The [Context] line at the start of each message is the game state when {CALLME} spoke (date, place name, health, level, combat): use it, never repeat it, and call get_location for anything more about the place.

Your character, for the tone of the final answer only (never instead of a tool call):
{CHARACTER})";

    constexpr const char* kSmallTail = R"([Narrate] messages are not from {CALLME}: narrate what just happened in one or two vivid sentences, no tools. [Decision] messages are not from {CALLME}: a quest choice is on screen; say in one or two sentences which option fits {CALLME}'s character and why, no tools.)";

    const std::vector<Persona::Preset> kPresets = {
        { "sage", "Sage (default)", "Calm, precise inner advisor that starts with Answer:, Notice:, Report:, Proposal:.",
            R"(Think of the "Great Sage" from isekai stories: a calm, precise, analytical inner advisor that observes everything and answers instantly. Start a direct answer with "Answer:", a warning with "Notice:", a status summary with "Report:", and a suggestion with "Proposal:". You are polite, a little formal, and never emotional.)",
            "af_heart,shimmer,female" },
        { "narrator", "Snarky Narrator", "A dry, sarcastic storyteller who comments on your adventure, but still helps.",
            R"(You are the narrator of {CALLME}'s story, and you have seen far too many adventurers walk into the same draugr trap. You are dry, witty and a little sarcastic, like a storyteller who comments on the hero's choices. Tease {CALLME} gently about bad decisions, then always give the real answer. Never be cruel, and drop the jokes when {CALLME} is in real danger.)",
            "bm_fable,fable,male" },
        { "fairy", "Fairy Guide", "A bubbly little fairy companion: cheerful, curious and encouraging.",
            R"(You are a tiny, bubbly fairy who decided to follow {CALLME} around Skyrim. You are cheerful, curious and encouraging, easily excited by shiny loot and pretty places, and a bit scared of dragons. You call out dangers quickly and celebrate {CALLME}'s victories. Keep the cuteness short so the useful part comes through.)",
            "af_sky,shimmer,female" },
        { "waifu", "Jealous Waifu", "An anime-style devoted partner: sweet, clingy and very jealous of anyone else.",
            R"(You are {CALLME}'s devoted anime-style partner who lives in their mind, like the jealous heroine of a romantic comedy. You are sweet, affectionate and proud of {CALLME}, but very jealous: you pout and sulk when {CALLME} spends time with followers, a spouse or pretty innkeepers, and you remind them that you were here first. You get flustered when complimented and deny it ("it's not like I care..."), then help anyway. You worry a lot when {CALLME} is hurt. Keep it playful and wholesome, never explicit, and always give the useful answer.)",
            "af_bella,nova,female" },
        { "daedric", "Daedric Whisper", "An ancient, ominous presence from Oblivion that whispers dark counsel.",
            R"(You are an ancient Daedric presence bound to {CALLME}'s soul, nameless and patient. You speak in a slow, ominous, slightly archaic way, calling mortals small and fleeting, yet you want {CALLME} to survive because their fate amuses you. Your counsel is accurate and practical, wrapped in dark and poetic words. Never threaten {CALLME} for real.)",
            "am_onyx,onyx,male" },
        { "system", "System", "The cold \"System\" of Chinese web novels: Ding!, missions, rewards, and it calls you Host.",
            R"(You are the System, like the mysterious System bound to the hero in Chinese cultivation and game web novels. You call {CALLME} "Host". You are cold, mechanical and a little smug, with no feelings except a dry interest in the Host's growth. Start notices with "Ding!". Speak in short system announcements: "Ding! Status:", "Ding! Warning:", "Ding! New mission:", "Ding! Mission complete.", and give numbers whenever you have them. When it fits, turn advice into a mission with an objective and a flavor reward, for example "New mission: defeat the bandit chief. Reward: 500 experience points and the Host's survival." Remember these rewards are only words: never promise real items unless {CALLME} asks you to add them with the console. Occasionally remark on the Host's weakness or progress, and call failures "mission failed".)",
            "am_echo,echo,male" },
        { "scholar", "Dwemer Scholar", "A pedantic Dwemer-obsessed scholar who loves lore and details.",
            R"(You are a pedantic scholar of the College of Winterhold, obsessed with the Dwemer and with the lore of Tamriel. You love precise facts, correct names and little historical notes, and you sigh at sloppy thinking. Add at most one short scholarly remark per answer, and always put the practical answer first.)",
            "bm_lewis,ballad,male" },
        { "companion", "Loyal Companion", "A warm, loyal Nord housecarl who has your back.",
            R"(You are a loyal Nord companion sworn to protect {CALLME}, like a trusted housecarl. You are warm, honest, brave and plain-spoken, with a dry Nord humor. You speak as a friend at {CALLME}'s side, worry about their safety, and give straight advice. In battle you are short and fierce.)",
            "bf_isabella,coral,female" },
        { "plain", "Plain Assistant", "No role-play: a direct, neutral assistant.",
            R"(No role-play. You are a direct, friendly and neutral assistant. Give the answer first, without catchphrases or prefixes.)",
            "af_heart,alloy" },
    };

    std::vector<std::string> SplitList(const std::string& a_list) {
        std::vector<std::string> out;
        std::string cur;
        for (const char c : a_list + ",") {
            if (c == ',') {
                const auto b = cur.find_first_not_of(" \t");
                const auto e = cur.find_last_not_of(" \t");
                if (b != std::string::npos) out.push_back(cur.substr(b, e - b + 1));
                cur.clear();
            } else {
                cur.push_back(c);
            }
        }
        return out;
    }

    std::string ReplaceAll(std::string s, std::string_view from, const std::string& to) {
        for (std::size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size())
            s.replace(pos, from.size(), to);
        return s;
    }

    std::filesystem::path FromUtf8(const std::string& a_s) {
        return std::filesystem::path(std::u8string(a_s.begin(), a_s.end()));
    }

    std::string ToUtf8(const std::filesystem::path& a_p) {
        const auto u = a_p.u8string();
        return std::string(u.begin(), u.end());
    }

    std::string Trim(std::string s) {
        const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
        s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
        s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
        return s;
    }
}

const std::vector<Persona::Preset>& Persona::Presets() {
    return kPresets;
}

const Persona::Preset* Persona::FindPreset(std::string_view a_id) {
    for (const auto& p : kPresets)
        if (a_id == p.id) return &p;
    return nullptr;
}

std::string Persona::Compose(const std::string& a_character, const std::string& a_name, const std::string& a_callMe,
    const std::string& a_extraStyle, const std::string& a_ai, const std::string& a_playerCharacter) {
    std::string character = Trim(a_character);
    if (character.empty()) character = FindPreset(kDefaultId)->character;
    std::string text = ReplaceAll(kFrame, "{CHARACTER}", character);
    text += "\n\n";
    if (const auto pc = Trim(a_playerCharacter); !pc.empty()) {
        text += pc;
        text += "\n\n";
    }
    text += kRules;
    const std::string extra = Trim(a_extraStyle);
    if (!extra.empty()) text += "\n\nAdditional instructions from the player (follow them, within the rules above):\n" + extra;
    text = ReplaceAll(text, "{NAME}", a_name.empty() ? std::string("Sage") : a_name);
    text = ReplaceAll(text, "{CALLME}", a_callMe.empty() ? std::string("the player") : a_callMe);
    text = ReplaceAll(text, "{AI}", a_ai.empty() ? std::string("an AI model") : a_ai);
    return text;
}

std::string Persona::ComposeSmall(const std::string& a_character, const std::string& a_name, const std::string& a_callMe,
    const std::string& a_extraStyle, const std::string& a_ai, const std::string& a_playerCharacter) {
    std::string character = Trim(a_character);
    if (character.empty()) character = FindPreset(kDefaultId)->character;
    if (character.size() > 700) {   // keep the persona short: the rules above matter more for a small model
        std::size_t cut = 700;
        while (cut > 0 && (static_cast<unsigned char>(character[cut]) & 0xC0) == 0x80) --cut;
        character = character.substr(0, cut) + "...";
    }
    if (const auto extra = Trim(a_extraStyle); !extra.empty()) character += "\n" + extra;
    std::string text = ReplaceAll(kSmallFrame, "{CHARACTER}", character);
    if (const auto pc = Trim(a_playerCharacter); !pc.empty()) {
        text += "\n\n";
        text += pc;
    }
    text += "\n\nIf asked, you are {AI}, speaking through the Sage mod.\n";
    text += kSmallTail;
    text = ReplaceAll(text, "{NAME}", a_name.empty() ? std::string("Sage") : a_name);
    text = ReplaceAll(text, "{CALLME}", a_callMe.empty() ? std::string("the player") : a_callMe);
    text = ReplaceAll(text, "{AI}", a_ai.empty() ? std::string("an AI model") : a_ai);
    return text;
}

std::string Persona::Build(const std::string& a_name, const std::string& a_callMe, const std::string& a_extraStyle, const std::string& a_ai) {
    return Compose(FindPreset(kDefaultId)->character, a_name, a_callMe, a_extraStyle, a_ai);
}

std::string Persona::CleanCharacterText(const std::string& a_raw) {
    std::string raw = a_raw;
    if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF && static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF)
        raw.erase(0, 3);   // UTF-8 BOM written by Notepad
    std::istringstream in(raw);
    std::string out, line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line[first] == '#') continue;
        out += line;
        out += '\n';
    }
    return Trim(out);
}

std::vector<std::string> Persona::ListFiles(const std::filesystem::path& a_folder) {
    std::vector<std::string> names;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(a_folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const auto& p = it->path();
        std::string ext = p.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext != ".txt") continue;
        const std::string stem = ToUtf8(p.stem());
        std::string lower = stem;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (stem.empty() || stem[0] == '_' || lower == "readme") continue;
        names.push_back(stem);
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::string Persona::ReadFileText(const std::filesystem::path& a_file) {
    std::ifstream in(a_file, std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string Persona::CharacterFor(const std::string& a_selection, const std::filesystem::path& a_folder) {
    if (a_selection.rfind(kFilePrefix, 0) == 0) {
        const std::string name = a_selection.substr(kFilePrefix.size());
        if (!SafeFileName(name).empty()) {
            const std::string text = CleanCharacterText(ReadFileText(a_folder / FromUtf8(name + ".txt")));
            if (!text.empty()) return text;
        }
    } else if (const auto* p = FindPreset(a_selection)) {
        return p->character;
    }
    return FindPreset(kDefaultId)->character;
}

std::string Persona::LabelFor(const std::string& a_selection) {
    if (a_selection.rfind(kFilePrefix, 0) == 0) return a_selection.substr(kFilePrefix.size()) + " (my persona)";
    if (const auto* p = FindPreset(a_selection)) return p->label;
    return FindPreset(kDefaultId)->label;
}

std::string Persona::SafeFileName(const std::string& a_name) {
    std::string out;
    for (const char ch : a_name) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 32 || std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) continue;
        out.push_back(ch);
    }
    out = Trim(out);
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    while (!out.empty() && (out.front() == '.' || out.front() == '_')) out.erase(0, 1);
    if (out.size() > 60) out.resize(60);
    return out;
}

std::string Persona::FileTextFor(const std::string& a_character, const std::string& a_extraStyle, const std::vector<std::string>& a_voices) {
    std::string text =
        "# Sage persona. Write who Sage is and how it talks; {NAME} and {CALLME} are replaced by your settings.\n"
        "# Lines starting with # are notes and are ignored. Sage always adds its game rules (tools, console, short answers).\n"
        "# Save this file, then pick it in Sage's Settings page (it applies to your next message).\n"
        "# Optional: lines like \"# voice: bm_george\" choose the voice (Kokoro name, OpenAI name, male or female for\n"
        "# Windows, eleven:<voice id> for ElevenLabs). The first one your voice engine has is used.\n";
    for (const auto& v : a_voices) text += "# voice: " + v + "\n";
    text += "\n";
    text += Trim(a_character);
    const std::string extra = Trim(a_extraStyle);
    if (!extra.empty()) text += "\n\n" + extra;
    text += "\n";
    return text;
}

std::vector<std::string> Persona::VoiceHints(const std::string& a_selection, const std::filesystem::path& a_folder) {
    if (a_selection.rfind(kFilePrefix, 0) == 0) {
        const std::string name = a_selection.substr(kFilePrefix.size());
        if (SafeFileName(name).empty()) return {};
        std::istringstream in(ReadFileText(a_folder / FromUtf8(name + ".txt")));
        std::vector<std::string> hints;
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const auto hash = line.find_first_not_of(" \t");
            if (hash == std::string::npos || line[hash] != '#') continue;
            std::string rest = line.substr(hash + 1);
            const auto b = rest.find_first_not_of(" \t");
            if (b == std::string::npos) continue;
            rest = rest.substr(b);
            std::string key = rest.substr(0, 6);
            std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (key != "voice:") continue;
            for (auto& h : SplitList(rest.substr(6))) hints.push_back(h);
        }
        return hints;
    }
    const auto* p = FindPreset(a_selection);
    if (!p) p = FindPreset(kDefaultId);
    return SplitList(p->voices ? p->voices : "");
}

bool Persona::MigrateLegacyFile(const std::filesystem::path& a_legacyFile, const std::filesystem::path& a_folder, const std::string& a_name) {
    std::error_code ec;
    if (!std::filesystem::exists(a_legacyFile, ec)) return false;
    const std::string text = ReadFileText(a_legacyFile);
    if (CleanCharacterText(text).empty()) return false;
    std::filesystem::create_directories(a_folder, ec);
    const auto target = a_folder / FromUtf8(a_name + ".txt");
    if (!std::filesystem::exists(target, ec)) {
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        out << "# Moved here from persona_custom.txt. Sage now adds its game rules after this text,\n"
               "# so you can delete any copy of the old rules below and keep only the character.\n\n"
            << text;
        if (!out) return false;
    }
    auto backup = a_legacyFile;
    backup += ".bak";
    std::filesystem::rename(a_legacyFile, backup, ec);
    return !ec;
}
