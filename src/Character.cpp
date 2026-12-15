#include "Character.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace {
    constexpr const char* kTemplate = R"(# My character. Write who you play; Sage reads it before every answer and when a quest choice comes up.
# Lines starting with # are notes for you and are ignored. Keep it short: a page is plenty.

Identity
- Race:
- Homeland:
- Fighting style:
- Goals:

Principles
1.
2.
3.

Politics and factions
- Civil war:
- Thalmor:

Quest decisions
- Paarthurnax:
- Dawnguard or vampires:
- Companions:
- Thieves Guild:
- Dark Brotherhood:
- Daedric Princes:

Anything else Sage should know (secrets, fears, how you like to play):
)";

    const std::vector<Character::Preset> kPresets = {
        { "nord", "Honorable Nord (Stormcloak)",
            R"(Identity
- Race: Nord, born in Eastmarch.
- Fighting style: one-handed axe and shield, heavy armor, a few shouts.
- Goals: a free Skyrim, a good death, a name the bards remember.

Principles
1. Honor: keep your word, face enemies openly, never strike the helpless.
2. Kin and hold: protect the people of Skyrim before anyone else.
3. Talos: the Ninth Divine is worshipped openly, whatever the Thalmor say.

Politics and factions
- Civil war: Stormcloaks, loyal to Ulfric but not blind to his faults.
- Thalmor: enemies. The White-Gold Concordat was a betrayal.

Quest decisions
- Paarthurnax: spare him, the Greybeards' way is respected.
- Dawnguard or vampires: Dawnguard.
- Companions: join, accept the beast blood only if it brings honor.
- Thieves Guild: avoid, thieves have no honor.
- Dark Brotherhood: destroy it.
- Daedric Princes: refuse their gifts when the price is an innocent life.)" },
        { "legion", "Imperial Legionnaire",
            R"(Identity
- Race: Imperial (or a loyal Nord of Solitude).
- Fighting style: sword and shield, heavy armor, some Restoration.
- Goals: keep the Empire whole so it can face the Thalmor later, rise in the Legion.

Principles
1. Duty: orders and the law come before personal feelings.
2. Order: a united Tamriel is stronger than proud, divided kingdoms.
3. Mercy when it costs nothing, firmness when it does.

Politics and factions
- Civil war: Imperial Legion, under General Tullius and Legate Rikke.
- Thalmor: a necessary evil for now, never a friend.

Quest decisions
- Paarthurnax: spare him, the old dragon is useful.
- Dawnguard or vampires: Dawnguard.
- Companions: join, they are honest warriors.
- Thieves Guild: avoid, or turn them in.
- Dark Brotherhood: destroy it, assassins threaten the Emperor.
- Daedric Princes: study them carefully, never serve them.)" },
        { "thief", "Shadow Thief",
            R"(Identity
- Race: any. Grew up on the streets of Riften.
- Fighting style: daggers, bow, sneak, lockpicking, pickpocket.
- Goals: wealth, freedom, and a name whispered in every tavern.

Principles
1. Profit: everything has a price, and a good deal beats a fight.
2. Loyalty to the crew, not to kings or gods.
3. No needless killing: dead marks cannot be robbed twice.

Politics and factions
- Civil war: stays out of it, sells to both sides.
- Thalmor: dangerous, rich, and worth robbing.

Quest decisions
- Paarthurnax: spare him.
- Dawnguard or vampires: whoever pays better, usually Dawnguard.
- Companions: maybe later, for the coin.
- Thieves Guild: join and restore it, become Guild Master and Nightingale.
- Dark Brotherhood: avoid, killers for hire are bad for business.
- Daedric Princes: Nocturnal is the patron; the others are bargains to weigh.)" },
        { "assassin", "Assassin of the Night Mother",
            R"(Identity
- Race: any. Cold, patient, quiet.
- Fighting style: sneak attacks, daggers, poisons, bow, Illusion.
- Goals: serve Sithis and rebuild the Dark Brotherhood.

Principles
1. The contract is sacred: every target named by the Night Mother dies.
2. Family: the Brotherhood comes before anyone else.
3. Silence: no witnesses, no boasting.

Politics and factions
- Civil war: does not care, both sides hire killers.
- Thalmor: targets like any other.

Quest decisions
- Paarthurnax: spare him, no contract names him.
- Dawnguard or vampires: vampires, Lord Harkon's gift suits the night.
- Companions: optional.
- Thieves Guild: friendly, useful allies.
- Dark Brotherhood: join and lead it.
- Daedric Princes: accept their power when it serves the work.)" },
        { "scholar", "College Scholar",
            R"(Identity
- Race: High Elf or Breton (or any curious mind).
- Fighting style: Destruction and Conjuration, light robes, wards, avoids melee.
- Goals: master every school of magic, uncover the Dwemer and the Eye of Magnus.

Principles
1. Knowledge: every ruin, book and artifact is worth studying.
2. Caution: magic is dangerous in careless hands, including your own.
3. Respect the College, question its masters.

Politics and factions
- Civil war: neutral; both sides distrust mages.
- Thalmor: their scholars are brilliant, their politics are not.

Quest decisions
- Paarthurnax: spare him, he is irreplaceable lore.
- Dawnguard or vampires: Dawnguard, but study the vampires' magic.
- Companions: not interested.
- Thieves Guild: avoid.
- Dark Brotherhood: destroy it.
- Daedric Princes: study them, collect their artifacts, never trust them.)" },
        { "necromancer", "Secret Necromancer",
            R"(Identity
- Race: any. Looks like an ordinary adventurer in public.
- Fighting style: Conjuration (raise the dead, bound weapons), a blade for appearances.
- Goals: master necromancy and conquer death itself, without being exposed.

Principles
1. Secrecy: never raise the dead in a town or in front of witnesses.
2. Power: forbidden knowledge is a tool, not a creed.
3. Pragmatism: the dead do not mind; the living do.

Politics and factions
- Civil war: whichever side asks fewer questions.
- Thalmor: enemies, they hunt mages who stray from their line.

Quest decisions
- Paarthurnax: spare him, ancient knowledge must survive.
- Dawnguard or vampires: Dawnguard in public, study the Soul Cairn in private.
- Companions: optional.
- Thieves Guild: optional.
- Dark Brotherhood: avoid.
- Daedric Princes: study their powers; Molag Bal's price is too high.)" },
        { "dawnguard", "Vampire Hunter (Dawnguard)",
            R"(Identity
- Race: any.
- Fighting style: crossbow, Restoration (Sun magic), sword, medium armor.
- Goals: wipe out Volkihar and every vampire nest in Skyrim.

Principles
1. Protect the living: no village is left to the night.
2. Faith: Stendarr and Arkay guide the hunt.
3. Vigilance: trust no pale stranger.

Politics and factions
- Civil war: secondary; vampires are the real enemy.
- Thalmor: distrusted.

Quest decisions
- Paarthurnax: spare him.
- Dawnguard or vampires: Dawnguard, always. Never accept Harkon's gift.
- Companions: join, but refuse the beast blood or cure it quickly.
- Thieves Guild: avoid.
- Dark Brotherhood: destroy it.
- Daedric Princes: refuse them, destroy Molag Bal's and Namira's works.)" },
        { "paladin", "Pious Paladin of the Divines",
            R"(Identity
- Race: any.
- Fighting style: two-handed weapon or mace and shield, heavy armor, Restoration.
- Goals: be a living example of the Nine (or Eight) Divines.

Principles
1. Righteousness: protect the innocent, never steal or lie.
2. Faith: pray at shrines, respect temples and priests.
3. Redemption: offer mercy to those who repent.

Politics and factions
- Civil war: chooses the side that protects the common folk.
- Thalmor: their ban on Talos worship is a crime against faith.

Quest decisions
- Paarthurnax: spare him, he repented long ago.
- Dawnguard or vampires: Dawnguard.
- Companions: join, refuse the beast blood.
- Thieves Guild: oppose.
- Dark Brotherhood: destroy it.
- Daedric Princes: refuse them; only Azura and Meridia may be tolerated.)" },
    };

    std::string Trim(std::string s) {
        const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
        s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
        s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
        return s;
    }

    std::string Lower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    std::filesystem::path FromUtf8(const std::string& a_s) { return std::filesystem::path(std::u8string(a_s.begin(), a_s.end())); }

    std::string ToUtf8(const std::filesystem::path& a_p) {
        const auto u = a_p.u8string();
        return std::string(u.begin(), u.end());
    }

    std::string CleanText(const std::string& a_raw) {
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

    // True when the text has more than the empty template's headings and dashes.
    bool HasContent(const std::string& a_bio) {
        const std::string empty = CleanText(kTemplate);
        std::string a, b;
        for (char c : a_bio)
            if (std::isalnum(static_cast<unsigned char>(c))) a.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        for (char c : empty)
            if (std::isalnum(static_cast<unsigned char>(c))) b.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        return !a.empty() && a != b;
    }
}

const std::vector<Character::Preset>& Character::Presets() { return kPresets; }

const Character::Preset* Character::FindPreset(std::string_view a_id) {
    for (const auto& p : kPresets)
        if (a_id == p.id) return &p;
    return nullptr;
}

std::string Character::Template() { return kTemplate; }

std::string Character::FileStem(const std::string& a_characterName) {
    std::string out;
    for (const char ch : a_characterName) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 32 || std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) continue;
        out.push_back(ch);
    }
    out = Trim(out);
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    while (!out.empty() && (out.front() == '.' || out.front() == '_')) out.erase(0, 1);
    if (out.size() > 60) out.resize(60);
    if (Lower(out) == "readme") out += "_";
    return out;
}

std::filesystem::path Character::FileFor(const std::filesystem::path& a_folder, const std::string& a_characterName) {
    const auto stem = FileStem(a_characterName);
    return stem.empty() ? std::filesystem::path() : a_folder / FromUtf8(stem + ".txt");
}

std::string Character::Load(const std::filesystem::path& a_folder, const std::string& a_characterName) {
    const auto path = FileFor(a_folder, a_characterName);
    if (path.empty()) return {};
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    const std::string text = CleanText(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
    return HasContent(text) ? text : std::string();
}

bool Character::Save(const std::filesystem::path& a_folder, const std::string& a_characterName, const std::string& a_text) {
    const auto path = FileFor(a_folder, a_characterName);
    if (path.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(a_folder, ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    std::string text = a_text;
    // Windows editors expect CRLF; normalize so the file looks right in Notepad.
    std::string crlf;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r')) crlf += '\r';
        crlf += text[i];
    }
    out << crlf;
    return static_cast<bool>(out);
}

std::vector<std::string> Character::ListFiles(const std::filesystem::path& a_folder) {
    std::vector<std::string> names;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(a_folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const auto& p = it->path();
        if (Lower(p.extension().string()) != ".txt") continue;
        const std::string stem = ToUtf8(p.stem());
        if (stem.empty() || stem[0] == '_' || Lower(stem) == "readme") continue;
        names.push_back(stem);
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::string Character::PromptSection(const std::string& a_bio, std::size_t a_maxChars) {
    std::string bio = Trim(a_bio);
    if (bio.empty()) return {};
    if (bio.size() > a_maxChars) {
        std::size_t cut = a_maxChars;
        while (cut > 0 && (static_cast<unsigned char>(bio[cut]) & 0xC0) == 0x80) --cut;   // do not split a UTF-8 character
        bio = bio.substr(0, cut) + "\n[...]";
    }
    return "{CALLME}'s character (their own roleplay notes; they describe who {CALLME} plays, not game facts):\n" + bio +
           "\n\nUse these notes to fit your advice to {CALLME}'s roleplay: when {CALLME} faces a choice, recommend the option that "
           "matches the character's principles and stances, and say in a few words why. If {CALLME} does something that goes "
           "against the notes, you may point it out once, gently. Never treat the notes as proof of what happened in the game: "
           "check with the tools.";
}

bool Character::IsStoryQuestType(int a_type) {
    switch (a_type) {
    case 1:    // main quest
    case 2:    // College of Winterhold
    case 3:    // Thieves Guild
    case 4:    // Dark Brotherhood
    case 5:    // Companions
    case 7:    // Daedric
    case 8:    // side quest
    case 9:    // civil war
    case 10:   // Dawnguard
    case 11:   // Dragonborn
        return true;
    default:
        return false;
    }
}

bool Character::IsQuestChoice(const std::vector<Option>& a_options) {
    if (a_options.size() < 2) return false;
    return std::any_of(a_options.begin(), a_options.end(), [](const Option& o) { return o.questChoice && !Trim(o.text).empty(); });
}

std::string Character::ChoiceKey(const std::string& a_speaker, const std::vector<Option>& a_options) {
    std::string key = a_speaker;
    for (const auto& o : a_options) {
        key += '\x1f';
        key += o.text;
    }
    return key;
}

std::string Character::DecisionRequest(const std::string& a_speaker, const std::vector<Option>& a_options) {
    std::string quest;
    for (const auto& o : a_options)
        if (o.questChoice && !o.quest.empty()) {
            quest = o.quest;
            break;
        }
    std::string text = "[Decision] " + (a_speaker.empty() ? std::string("Someone") : a_speaker);
    if (!quest.empty()) text += " (quest: " + quest + ")";
    text += " is waiting for the player's answer. The options on screen are:";
    int n = 0;
    for (const auto& o : a_options) {
        const auto t = Trim(o.text);
        if (t.empty()) continue;
        text += "\n" + std::to_string(++n) + ". " + t;
    }
    return text;
}
