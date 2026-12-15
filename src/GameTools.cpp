#include "GameTools.h"
#include "Config.h"
#include "Dialogue.h"
#include "EventLog.h"
#include "Screenshot.h"
#include "Chat.h"
#include "Input.h"

namespace {
    std::atomic<bool> g_gameLoaded{ false };

    constexpr float kUnitsPerMeter = 70.0f;   // about 1.43 cm per game unit

    // ------------------------------------------------------------------ helpers

    // Runs a function on the game's main thread and waits for its result.
    // Never call this from the main thread itself.
    template <class F>
    auto OnGameThread(F&& a_func, std::chrono::milliseconds a_timeout = 5000ms) -> std::optional<std::invoke_result_t<F>> {
        using R = std::invoke_result_t<F>;
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(a_func));
        auto future = task->get_future();
        auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) return std::nullopt;
        tasks->AddTask([task]() { (*task)(); });
        if (future.wait_for(a_timeout) != std::future_status::ready) return std::nullopt;
        try {
            return future.get();
        } catch (const std::exception& e) {
            logger::error("GameTools: game-thread task failed: {}", e.what());
            return std::nullopt;
        }
    }

    std::string Lower(std::string_view a_s) {
        std::string r(a_s);
        std::transform(r.begin(), r.end(), r.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return r;
    }

    std::string Str(const char* a_s) { return (a_s && *a_s) ? std::string(a_s) : std::string(); }

    // "Skyrim.esm|0x012EB7" for forms from plugins, "0xFF001234" for forms made at runtime.
    std::string FormIdString(const RE::TESForm* a_form) {
        if (!a_form) return {};
        const auto id = a_form->GetFormID();
        if (auto* file = a_form->GetFile(0)) {
            const bool light = (id >> 24) == 0xFE;
            const auto local = light ? (id & 0xFFF) : (id & 0xFFFFFF);
            return std::format("{}|0x{:06X}", file->GetFilename(), local);
        }
        return std::format("0x{:08X}", id);
    }

    // The id the game's console expects (load order included), e.g. "0001A2B3" or "FE012345".
    std::string ConsoleId(const RE::TESForm* a_form) {
        return a_form ? std::format("{:08X}", a_form->GetFormID()) : std::string();
    }

    // Writes "<key>" (plugin|local id, for the other tools) and "<key minus id>console_id" (for console commands).
    void PutIds(json& a_j, const std::string& a_key, const RE::TESForm* a_form) {
        if (!a_form) return;
        a_j[a_key] = FormIdString(a_form);
        const std::string prefix = a_key.size() > 2 ? a_key.substr(0, a_key.size() - 2) : std::string();
        a_j[prefix + "console_id"] = ConsoleId(a_form);
    }

    RE::TESForm* ParseFormId(std::string a_text) {
        auto trim = [](std::string s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
            return s;
        };
        a_text = trim(a_text);
        auto parseHex = [](std::string h) -> std::optional<RE::FormID> {
            if (h.starts_with("0x") || h.starts_with("0X")) h = h.substr(2);
            if (h.empty() || h.size() > 8) return std::nullopt;
            try {
                return static_cast<RE::FormID>(std::stoul(h, nullptr, 16));
            } catch (...) {
                return std::nullopt;
            }
        };
        if (auto bar = a_text.find('|'); bar != std::string::npos) {
            auto plugin = trim(a_text.substr(0, bar));
            auto id = parseHex(trim(a_text.substr(bar + 1)));
            if (!id) return nullptr;
            auto* dh = RE::TESDataHandler::GetSingleton();
            return dh ? dh->LookupForm(*id & 0xFFFFFF, plugin) : nullptr;
        }
        auto id = parseHex(a_text);
        return id ? RE::TESForm::LookupByID(*id) : nullptr;
    }

    std::string AVName(RE::ActorValue a_av) {
        if (a_av == RE::ActorValue::kNone) return {};
        if (auto* info = RE::ActorValueList::GetActorValueInfo(a_av)) {
            if (const char* n = info->GetFullName(); n && *n) return n;
        }
        return Str(RE::ActorValueList::GetActorValueName(a_av));
    }

    const char* SpellTypeName(RE::MagicSystem::SpellType a_type) {
        using T = RE::MagicSystem::SpellType;
        switch (a_type) {
        case T::kSpell: return "spell";
        case T::kDisease: return "disease";
        case T::kPower: return "greater power";
        case T::kLesserPower: return "lesser power";
        case T::kAbility: return "ability (passive)";
        case T::kPoison: return "poison";
        case T::kEnchantment: return "enchantment";
        case T::kPotion: return "potion";
        case T::kWortCraft: return "ingredient";
        case T::kLeveledSpell: return "leveled spell";
        case T::kAddiction: return "addiction";
        case T::kVoicePower: return "shout";
        case T::kStaffEnchantment: return "staff enchantment";
        case T::kScroll: return "scroll";
        default: return "other";
        }
    }

    const char* CastingTypeName(RE::MagicSystem::CastingType a_type) {
        using T = RE::MagicSystem::CastingType;
        switch (a_type) {
        case T::kConstantEffect: return "constant";
        case T::kFireAndForget: return "fire and forget";
        case T::kConcentration: return "concentration";
        case T::kScroll: return "scroll";
        default: return "other";
        }
    }

    const char* DeliveryName(RE::MagicSystem::Delivery a_d) {
        using D = RE::MagicSystem::Delivery;
        switch (a_d) {
        case D::kSelf: return "self";
        case D::kTouch: return "touch";
        case D::kAimed: return "aimed";
        case D::kTargetActor: return "target actor";
        case D::kTargetLocation: return "target location";
        default: return "none";
        }
    }

    const char* WeaponTypeName(RE::WEAPON_TYPE a_t) {
        switch (a_t) {
        case RE::WEAPON_TYPE::kHandToHandMelee: return "hand to hand";
        case RE::WEAPON_TYPE::kOneHandSword: return "one-handed sword";
        case RE::WEAPON_TYPE::kOneHandDagger: return "dagger";
        case RE::WEAPON_TYPE::kOneHandAxe: return "one-handed axe";
        case RE::WEAPON_TYPE::kOneHandMace: return "one-handed mace";
        case RE::WEAPON_TYPE::kTwoHandSword: return "two-handed sword";
        case RE::WEAPON_TYPE::kTwoHandAxe: return "two-handed axe/hammer";
        case RE::WEAPON_TYPE::kBow: return "bow";
        case RE::WEAPON_TYPE::kStaff: return "staff";
        case RE::WEAPON_TYPE::kCrossbow: return "crossbow";
        default: return "weapon";
        }
    }

    std::string ReplaceAll(std::string s, std::string_view from, const std::string& to) {
        for (std::size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size())
            s.replace(pos, from.size(), to);
        return s;
    }

    std::string FormatNumber(float v) {
        if (std::fabs(v - std::round(v)) < 0.05f) return std::format("{}", static_cast<int>(std::round(v)));
        return std::format("{:.1f}", v);
    }

    // Effect descriptions use <mag>, <dur> and <area> placeholders.
    std::string EffectDescription(const RE::Effect* a_effect) {
        if (!a_effect || !a_effect->baseEffect) return {};
        std::string d = a_effect->baseEffect->magicItemDescription.c_str();
        d = ReplaceAll(d, "<mag>", FormatNumber(a_effect->effectItem.magnitude));
        d = ReplaceAll(d, "<dur>", std::to_string(a_effect->effectItem.duration));
        d = ReplaceAll(d, "<area>", std::to_string(a_effect->effectItem.area));
        return d;
    }

    json EffectsJson(RE::MagicItem* a_item) {
        json arr = json::array();
        if (!a_item) return arr;
        for (auto* eff : a_item->effects) {
            if (!eff || !eff->baseEffect) continue;
            json e;
            e["effect"] = Str(eff->baseEffect->GetFullName());
            if (eff->effectItem.magnitude > 0.0f) e["magnitude"] = eff->effectItem.magnitude;
            if (eff->effectItem.area > 0) e["area_ft"] = eff->effectItem.area;
            if (eff->effectItem.duration > 0) e["duration_s"] = eff->effectItem.duration;
            if (auto d = EffectDescription(eff); !d.empty()) e["description"] = d;
            arr.push_back(std::move(e));
        }
        return arr;
    }

    json SpellJson(RE::SpellItem* a_spell, RE::Actor* a_caster, bool a_details) {
        json j;
        if (!a_spell) return j;
        j["name"] = Str(a_spell->GetName());
        PutIds(j, "id", a_spell);
        j["type"] = SpellTypeName(a_spell->GetSpellType());
        if (auto school = AVName(a_spell->GetAssociatedSkill()); !school.empty()) j["school"] = school;
        j["casting"] = CastingTypeName(a_spell->GetCastingType());
        j["delivery"] = DeliveryName(a_spell->GetDelivery());
        if (a_caster && a_spell->GetSpellType() == RE::MagicSystem::SpellType::kSpell)
            j["magicka_cost"] = static_cast<int>(a_spell->CalculateMagickaCost(a_caster));
        if (auto* costliest = a_spell->GetCostliestEffectItem(); costliest && costliest->baseEffect) {
            const int minSkill = costliest->baseEffect->GetMinimumSkillLevel();
            const char* level = minSkill >= 100 ? "master" : minSkill >= 75 ? "expert" : minSkill >= 50 ? "adept" : minSkill >= 25 ? "apprentice" : "novice";
            if (a_spell->GetSpellType() == RE::MagicSystem::SpellType::kSpell) j["level"] = level;
        }
        if (a_details) j["effects"] = EffectsJson(a_spell);
        else if (auto* c = a_spell->GetCostliestEffectItem(); c) j["main_effect"] = EffectDescription(c);
        return j;
    }

    float AVCurrent(RE::Actor* a, RE::ActorValue av) { return a->AsActorValueOwner()->GetActorValue(av); }
    float AVMax(RE::Actor* a, RE::ActorValue av) {
        return a->AsActorValueOwner()->GetPermanentActorValue(av) +
               a->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, av);
    }

    std::string HandName(RE::TESForm* a_obj) {
        if (!a_obj) return {};
        return Str(a_obj->GetName());
    }

    std::string ActorName(RE::Actor* a) {
        if (!a) return {};
        if (auto n = Str(a->GetDisplayFullName()); !n.empty()) return n;
        if (auto* base = a->GetActorBase()) return Str(base->GetName());
        return {};
    }

    json ActorJson(RE::Actor* a, RE::PlayerCharacter* player) {
        json j;
        j["name"] = ActorName(a);
        PutIds(j, "id", a);
        if (auto* race = a->GetRace()) j["race"] = Str(race->GetFullName());
        j["level"] = a->GetLevel();
        if (auto* base = a->GetActorBase()) {
            if (base->npcClass) j["class"] = Str(base->npcClass->GetFullName());
            j["sex"] = base->GetSex() == RE::SEX::kFemale ? "female" : "male";
        }
        const float dist = a->GetPosition().GetDistance(player->GetPosition());
        j["distance_m"] = std::round(dist / kUnitsPerMeter * 10.0f) / 10.0f;
        if (a->IsDead()) {
            j["dead"] = true;
            return j;
        }
        const float hpMax = AVMax(a, RE::ActorValue::kHealth);
        if (hpMax > 0.0f) j["health_pct"] = static_cast<int>(std::clamp(AVCurrent(a, RE::ActorValue::kHealth) / hpMax, 0.0f, 1.0f) * 100.0f);
        j["hostile_to_you"] = a->IsHostileToActor(player);
        if (a->IsPlayerTeammate()) j["your_follower"] = true;
        if (a->IsInCombat()) {
            j["in_combat"] = true;
            if (auto tgt = a->GetActorRuntimeData().currentCombatTarget.get(); tgt) {
                j["fighting"] = tgt.get() == player ? std::string("you") : ActorName(tgt.get());
            }
        }
        if (a->IsEssential()) j["essential"] = true;
        if (a->IsGuard()) j["guard"] = true;
        if (a->AsActorState()->IsBleedingOut()) j["bleeding_out"] = true;
        if (a->IsSneaking()) j["sneaking"] = true;
        if (auto r = HandName(a->GetEquippedObject(false)); !r.empty()) j["right_hand"] = r;
        if (auto l = HandName(a->GetEquippedObject(true)); !l.empty()) j["left_hand"] = l;
        if (a->WhoIsCasting() != 0) {
            for (auto src : { RE::MagicSystem::CastingSource::kLeftHand, RE::MagicSystem::CastingSource::kRightHand, RE::MagicSystem::CastingSource::kOther }) {
                if (auto* caster = a->GetMagicCaster(src); caster && caster->currentSpell) {
                    j["casting"] = Str(caster->currentSpell->GetName());
                    break;
                }
            }
            if (!j.contains("casting")) j["casting"] = "a spell";
        }
        if (a->IsPowerAttacking()) j["power_attacking"] = true;
        if (a->IsBlocking()) j["blocking"] = true;
        return j;
    }

    std::string WeatherText() {
        auto* sky = RE::Sky::GetSingleton();
        if (!sky || !sky->currentWeather) return {};
        auto* w = sky->currentWeather;
        using F = RE::TESWeather::WeatherDataFlag;
        std::string kind;
        if (w->data.flags.any(F::kSnow)) kind = "snowing";
        else if (w->data.flags.any(F::kRainy)) kind = "raining";
        else if (w->data.flags.any(F::kCloudy)) kind = "cloudy";
        else if (w->data.flags.any(F::kPleasant)) kind = "clear";
        std::string id = Str(w->GetFormEditorID());
        if (!id.empty()) return kind.empty() ? id : std::format("{} ({})", kind, id);
        return kind;
    }

    std::string DateText() {
        auto* cal = RE::Calendar::GetSingleton();
        if (!cal) return {};
        char buf[256]{};
        cal->GetTimeDateString(buf, sizeof(buf), true);
        return buf;
    }

    RE::PlayerCharacter* LoadedPlayer() {
        if (!g_gameLoaded) return nullptr;
        auto* p = RE::PlayerCharacter::GetSingleton();
        return (p && p->Is3DLoaded()) ? p : nullptr;
    }

    // ---- keywords, material, recipes, descriptions (for any record)
    std::string EditorIdOf(const RE::TESForm* a_form) {
        const char* ed = a_form ? a_form->GetFormEditorID() : nullptr;
        return (ed && *ed) ? std::string(ed) : std::string();
    }

    json KeywordList(RE::TESForm* a_form) {
        json arr = json::array();
        auto* kf = a_form ? a_form->As<RE::BGSKeywordForm>() : nullptr;
        if (!kf || !kf->keywords) return arr;
        for (std::uint32_t i = 0; i < kf->numKeywords; ++i) {
            auto* k = kf->keywords[i];
            if (!k) continue;
            auto ed = EditorIdOf(k);
            arr.push_back(ed.empty() ? ConsoleId(k) : ed);
        }
        return arr;
    }

    // "Ebony" from WeapMaterialEbony, "StalhrimHeavy" from DLC2ArmorMaterialStalhrimHeavy, etc.
    std::string MaterialOf(RE::TESForm* a_form) {
        auto* kf = a_form ? a_form->As<RE::BGSKeywordForm>() : nullptr;
        if (!kf || !kf->keywords) return {};
        for (std::uint32_t i = 0; i < kf->numKeywords; ++i) {
            auto ed = EditorIdOf(kf->keywords[i]);
            const auto low = Lower(ed);
            const auto pos = low.find("material");
            if (pos == std::string::npos) continue;
            auto rest = ed.substr(pos + 8);
            if (!rest.empty()) return rest;
        }
        return {};
    }

    std::string StationName(RE::BGSKeyword* a_kw) {
        const auto ed = EditorIdOf(a_kw);
        static const std::unordered_map<std::string, std::string> names = {
            { "CraftingSmithingForge", "forge" }, { "CraftingSmithingSkyforge", "Skyforge" },
            { "CraftingSmithingSharpeningWheel", "grindstone (improving weapons)" },
            { "CraftingSmithingArmorTable", "workbench (improving armor)" }, { "CraftingSmelter", "smelter" },
            { "CraftingTanningRack", "tanning rack" }, { "CraftingCookpot", "cooking pot" }, { "BYOHCraftingOven", "oven" },
            { "CraftingSmithingStaffEnchanter", "staff enchanter" }, { "DLC2StaffEnchanter", "staff enchanter" },
        };
        if (auto it = names.find(ed); it != names.end()) return it->second;
        return ed.empty() ? std::string("crafting station") : ed;
    }

    // How a thing is crafted or improved (from the load order's recipes).
    json RecipesFor(RE::TESForm* a_form) {
        json arr = json::array();
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh || !a_form) return arr;
        for (auto* c : dh->GetFormArray<RE::BGSConstructibleObject>()) {
            if (!c || c->createdItem != a_form) continue;
            json r;
            r["station"] = StationName(c->benchKeyword);
            json items = json::array();
            for (std::uint32_t i = 0; i < c->requiredItems.numContainerObjects; ++i) {
                auto* co = c->requiredItems.containerObjects[i];
                if (!co || !co->obj) continue;
                std::string n = Str(co->obj->GetName());
                if (n.empty()) n = ConsoleId(co->obj);
                items.push_back(std::format("{} x {}", co->count, n));
            }
            r["needs"] = items;
            if (c->data.numConstructed > 1) r["makes"] = c->data.numConstructed;
            arr.push_back(std::move(r));
            if (arr.size() >= 8) break;
        }
        return arr;
    }

    std::string DescriptionOf(RE::TESForm* a_form, std::size_t a_max) {
        auto* d = a_form ? a_form->As<RE::TESDescription>() : nullptr;
        if (!d) return {};
        RE::BSString out;
        d->GetDescription(out, a_form);
        std::string text = out.c_str() ? out.c_str() : "";
        if (text.size() > a_max) text = text.substr(0, a_max) + " [...]";
        return text;
    }

    GameTools::Result Error(std::string a_msg) { return { std::move(a_msg), {}, {}, true }; }
    GameTools::Result Ok(const json& a_j) { return { a_j.dump(-1, ' ', false, json::error_handler_t::replace), {}, {}, false }; }

    // Wraps a game-thread job that returns json (or an error string).
    using GameJob = std::function<std::variant<json, std::string>()>;
    GameTools::Result RunJob(GameJob a_job) {
        auto r = OnGameThread([job = std::move(a_job)]() { return job(); });
        if (!r) return Error("The game did not answer in time (it may be loading or paused in a menu). Try again in a moment.");
        if (auto* err = std::get_if<std::string>(&*r)) return Error(*err);
        return Ok(std::get<json>(*r));
    }

    const char* kNoGame = "No game is loaded yet (the player is in the main menu or a loading screen).";

    // ------------------------------------------------------------------ tools

    GameTools::Result PlayerStatus(const json&) {
        return RunJob([]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            json j;
            j["name"] = ActorName(p);
            if (auto* race = p->GetRace()) j["race"] = Str(race->GetFullName());
            j["level"] = p->GetLevel();
            for (auto [key, av] : { std::pair{ "health", RE::ActorValue::kHealth }, std::pair{ "magicka", RE::ActorValue::kMagicka }, std::pair{ "stamina", RE::ActorValue::kStamina } }) {
                j[key] = std::format("{}/{}", static_cast<int>(AVCurrent(p, av)), static_cast<int>(AVMax(p, av)));
            }
            j["gold"] = p->GetGoldAmount();
            j["carry_weight"] = std::format("{}/{}", static_cast<int>(AVCurrent(p, RE::ActorValue::kInventoryWeight)), static_cast<int>(AVCurrent(p, RE::ActorValue::kCarryWeight)));
            j["armor_rating"] = static_cast<int>(AVCurrent(p, RE::ActorValue::kDamageResist));
            json resist;
            for (auto [key, av] : { std::pair{ "fire", RE::ActorValue::kResistFire }, std::pair{ "frost", RE::ActorValue::kResistFrost },
                                     std::pair{ "shock", RE::ActorValue::kResistShock }, std::pair{ "magic", RE::ActorValue::kResistMagic },
                                     std::pair{ "poison", RE::ActorValue::kPoisonResist }, std::pair{ "disease", RE::ActorValue::kResistDisease } }) {
                const int v = static_cast<int>(AVCurrent(p, av));
                if (v != 0) resist[key] = std::format("{}%", v);
            }
            if (!resist.empty()) j["resistances"] = resist;
            j["in_combat"] = p->IsInCombat();
            j["sneaking"] = p->IsSneaking();
            j["weapon_drawn"] = p->AsActorState()->IsWeaponDrawn();
            if (p->IsOnMount()) j["riding"] = true;
            if (auto r = HandName(p->GetEquippedObject(false)); !r.empty()) j["right_hand"] = r;
            if (auto l = HandName(p->GetEquippedObject(true)); !l.empty()) j["left_hand"] = l;
            if (auto* power = p->GetActorRuntimeData().selectedPower) j["equipped_power_or_shout"] = Str(power->GetName());

            json worn = json::array();
            for (auto& [obj, data] : p->GetInventory()) {
                if (data.second && data.second->IsWorn() && obj && obj->Is(RE::FormType::Armor))
                    worn.push_back(Str(data.second->GetDisplayName()));
            }
            j["worn"] = worn;

            json effects = json::array();
            if (auto* list = p->AsMagicTarget()->GetActiveEffectList()) {
                for (auto* ae : *list) {
                    if (!ae || !ae->effect || !ae->effect->baseEffect) continue;
                    if (ae->flags.any(RE::ActiveEffect::Flag::kInactive, RE::ActiveEffect::Flag::kDispelled)) continue;
                    auto* base = ae->effect->baseEffect;
                    if (base->data.flags.any(RE::EffectSetting::EffectSettingData::Flag::kHideInUI)) continue;
                    json e;
                    e["effect"] = Str(base->GetFullName());
                    if (ae->spell) e["from"] = Str(ae->spell->GetName());
                    if (ae->magnitude != 0.0f) e["magnitude"] = std::round(ae->magnitude * 10.0f) / 10.0f;
                    if (ae->duration > 0.0f) e["seconds_left"] = static_cast<int>(std::max(0.0f, ae->duration - ae->elapsedSeconds));
                    effects.push_back(std::move(e));
                    if (effects.size() >= 50) break;
                }
            }
            j["active_effects"] = effects;
            return j;
        });
    }

    GameTools::Result Location(const json&) {
        return RunJob([]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            json j;
            if (auto* loc = p->GetCurrentLocation()) {
                j["location"] = Str(loc->GetFullName());
                if (loc->parentLoc) j["inside_of"] = Str(loc->parentLoc->GetFullName());
            }
            if (auto* cell = p->GetParentCell()) {
                std::string cname = Str(cell->GetFullName());
                if (cname.empty()) cname = Str(cell->GetFormEditorID());
                if (!cname.empty()) j["cell"] = cname;
                j["interior"] = cell->IsInteriorCell();
            }
            if (auto* ws = p->GetWorldspace()) j["worldspace"] = Str(ws->GetFullName());
            const auto pos = p->GetPosition();
            j["position"] = { static_cast<int>(pos.x), static_cast<int>(pos.y), static_cast<int>(pos.z) };
            j["date_time"] = DateText();
            if (auto w = WeatherText(); !w.empty()) j["weather"] = w;
            return j;
        });
    }

    GameTools::Result NearbyActors(const json& a_args) {
        const float radiusM = a_args.value("radius_m", 60.0f);
        const bool includeDead = a_args.value("include_dead", false);
        const int maxCount = std::clamp(a_args.value("max", 25), 1, 60);
        return RunJob([=]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            auto* lists = RE::ProcessLists::GetSingleton();
            if (!lists) return std::string("Actor list unavailable.");
            const float radius = std::clamp(radiusM, 1.0f, 500.0f) * kUnitsPerMeter;
            std::vector<std::pair<float, RE::Actor*>> found;
            for (auto& handle : lists->highActorHandles) {
                auto ptr = handle.get();
                auto* a = ptr.get();
                if (!a || a == p) continue;
                if (a->IsDead() && !includeDead) continue;
                if (a->IsDisabled() || !a->Is3DLoaded()) continue;
                const float d = a->GetPosition().GetDistance(p->GetPosition());
                if (d <= radius) found.emplace_back(d, a);
            }
            std::sort(found.begin(), found.end(), [](auto& x, auto& y) { return x.first < y.first; });
            json j;
            json arr = json::array();
            int hostiles = 0;
            for (auto& [d, a] : found) {
                if (!a->IsDead() && a->IsHostileToActor(p)) hostiles++;
                if (static_cast<int>(arr.size()) < maxCount) arr.push_back(ActorJson(a, p));
            }
            j["count"] = found.size();
            j["hostile_count"] = hostiles;
            j["actors"] = arr;
            return j;
        });
    }

    GameTools::Result Quests(const json& a_args) {
        const bool includeMisc = a_args.value("include_misc", true);
        return RunJob([=]() -> std::variant<json, std::string> {
            if (!LoadedPlayer()) return std::string(kNoGame);
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) return std::string("Data unavailable.");
            json arr = json::array();
            for (auto* q : dh->GetFormArray<RE::TESQuest>()) {
                if (!q || !q->IsRunning() || q->IsCompleted()) continue;
                std::string qname = Str(q->GetFullName());
                if (qname.empty()) continue;
                json objectives = json::array();
                for (auto* obj : q->objectives) {
                    if (!obj) continue;
                    if (obj->state.get() != RE::QUEST_OBJECTIVE_STATE::kDisplayed) continue;
                    objectives.push_back(Str(obj->displayText.c_str()));
                }
                if (objectives.empty()) continue;
                const bool misc = q->GetType() == RE::QUEST_DATA::Type::kMiscellaneous;
                if (misc && !includeMisc) continue;
                json e;
                e["quest"] = qname;
                PutIds(e, "id", q);
                if (q->IsActive()) e["tracked"] = true;
                if (misc) e["misc"] = true;
                e["objectives"] = objectives;
                e["stage"] = q->GetCurrentStageID();
                arr.push_back(std::move(e));
            }
            json j;
            j["quests"] = arr;
            j["note"] = "Objective text may contain <Alias=...> placeholders for quest targets.";
            return j;
        });
    }

    bool MatchesCategory(RE::TESBoundObject* a_obj, const std::string& a_cat) {
        if (a_cat.empty() || a_cat == "all") return true;
        using FT = RE::FormType;
        if (a_cat == "weapons") return a_obj->Is(FT::Weapon);
        if (a_cat == "armor") return a_obj->Is(FT::Armor);
        if (a_cat == "ammo") return a_obj->Is(FT::Ammo);
        if (a_cat == "books") return a_obj->Is(FT::Book);
        if (a_cat == "ingredients") return a_obj->Is(FT::Ingredient);
        if (a_cat == "scrolls") return a_obj->Is(FT::Scroll);
        if (a_cat == "soulgems") return a_obj->Is(FT::SoulGem);
        if (a_cat == "keys") return a_obj->Is(FT::KeyMaster);
        if (a_cat == "misc") return a_obj->Is(FT::Misc) || a_obj->Is(FT::Light);
        if (auto* alch = a_obj->As<RE::AlchemyItem>()) {
            if (a_cat == "potions") return !alch->IsFood() && !alch->IsPoison();
            if (a_cat == "poisons") return alch->IsPoison();
            if (a_cat == "food") return alch->IsFood();
        }
        return false;
    }

    GameTools::Result Inventory(const json& a_args) {
        const std::string cat = Lower(a_args.value("category", std::string("all")));
        const std::string filter = Lower(a_args.value("name_contains", std::string()));
        const int maxCount = std::clamp(a_args.value("max", 120), 1, 400);
        return RunJob([=]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            json arr = json::array();
            int total = 0;
            for (auto& [obj, data] : p->GetInventory()) {
                if (!obj || data.first <= 0 || !data.second) continue;
                if (!MatchesCategory(obj, cat)) continue;
                std::string name = Str(data.second->GetDisplayName());
                if (name.empty()) continue;
                if (!filter.empty() && Lower(name).find(filter) == std::string::npos) continue;
                total++;
                if (static_cast<int>(arr.size()) >= maxCount) continue;
                json e;
                e["name"] = name;
                e["count"] = data.first;
                e["value"] = obj->GetGoldValue();
                e["weight"] = std::round(obj->GetWeight() * 10.0f) / 10.0f;
                if (data.second->IsWorn()) e["equipped"] = true;
                if (data.second->IsEnchanted()) e["enchanted"] = true;
                if (auto* alch = obj->As<RE::AlchemyItem>()) e["effects"] = EffectsJson(alch);
                else if (auto* weap = obj->As<RE::TESObjectWEAP>()) e["damage"] = weap->GetAttackDamage();
                if (auto mat = MaterialOf(obj); !mat.empty()) e["material"] = mat;
                else if (auto* armo = obj->As<RE::TESObjectARMO>()) e["armor_rating"] = static_cast<int>(armo->GetArmorRating());
                else if (auto* book = obj->As<RE::TESObjectBOOK>(); book && book->TeachesSpell()) {
                    if (auto* sp = book->GetSpell()) {
                        e["teaches_spell"] = Str(sp->GetName());
                        e["teaches_spell_console_id"] = ConsoleId(sp);
                        e["player_knows_spell"] = p->HasSpell(sp);
                    }
                }
                PutIds(e, "id", obj);
                arr.push_back(std::move(e));
            }
            json j;
            j["matching_items"] = total;
            j["items"] = arr;
            if (total > maxCount) j["note"] = std::format("Only the first {} items are listed; use name_contains or category to narrow down.", maxCount);
            return j;
        });
    }

    GameTools::Result Spells(const json& a_args) {
        const bool details = a_args.value("details", false);
        return RunJob([=]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            std::vector<RE::SpellItem*> spells;
            auto add = [&](RE::SpellItem* s) {
                if (s && std::find(spells.begin(), spells.end(), s) == spells.end()) spells.push_back(s);
            };
            if (auto* base = p->GetActorBase()) {
                if (auto* list = base->GetSpellList(); list && list->spells) {
                    for (std::uint32_t i = 0; i < list->numSpells; ++i) add(list->spells[i]);
                }
            }
            if (auto* raceList = p->GetRace() ? p->GetRace()->actorEffects : nullptr; raceList && raceList->spells) {
                for (std::uint32_t i = 0; i < raceList->numSpells; ++i) add(raceList->spells[i]);
            }
            for (auto* s : p->GetActorRuntimeData().addedSpells) add(s);

            json castable = json::array();
            json powers = json::array();
            for (auto* s : spells) {
                const auto t = s->GetSpellType();
                if (t == RE::MagicSystem::SpellType::kSpell) castable.push_back(SpellJson(s, p, details));
                else if (t == RE::MagicSystem::SpellType::kPower || t == RE::MagicSystem::SpellType::kLesserPower) powers.push_back(SpellJson(s, p, details));
            }
            json shouts = json::array();
            if (auto* base = p->GetActorBase()) {
                if (auto* list = base->GetSpellList(); list && list->shouts) {
                    for (std::uint32_t i = 0; i < list->numShouts; ++i) {
                        auto* sh = list->shouts[i];
                        if (!sh) continue;
                        json e;
                        e["name"] = Str(sh->GetName());
                        json words = json::array();
                        for (auto& v : sh->variations) {
                            if (v.word) words.push_back(Str(v.word->GetFullName()));
                        }
                        e["words"] = words;
                        PutIds(e, "id", sh);
                        shouts.push_back(std::move(e));
                    }
                }
            }
            json j;
            j["spells"] = castable;
            j["powers"] = powers;
            j["shouts"] = shouts;
            return j;
        });
    }

    GameTools::Result SkillsAndPerks(const json& a_args) {
        const bool includePerks = a_args.value("include_perks", true);
        return RunJob([=]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            json skills;
            const RE::ActorValue avs[] = {
                RE::ActorValue::kOneHanded, RE::ActorValue::kTwoHanded, RE::ActorValue::kArchery, RE::ActorValue::kBlock,
                RE::ActorValue::kSmithing, RE::ActorValue::kHeavyArmor, RE::ActorValue::kLightArmor, RE::ActorValue::kPickpocket,
                RE::ActorValue::kLockpicking, RE::ActorValue::kSneak, RE::ActorValue::kAlchemy, RE::ActorValue::kSpeech,
                RE::ActorValue::kAlteration, RE::ActorValue::kConjuration, RE::ActorValue::kDestruction, RE::ActorValue::kIllusion,
                RE::ActorValue::kRestoration, RE::ActorValue::kEnchanting
            };
            for (auto av : avs) skills[AVName(av)] = static_cast<int>(p->AsActorValueOwner()->GetBaseActorValue(av));
            json j;
            j["skills"] = skills;
            j["level"] = p->GetLevel();
            if (includePerks) {
                json perks = json::array();
                if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                    for (auto* perk : dh->GetFormArray<RE::BGSPerk>()) {
                        if (!perk || !perk->data.playable || perk->data.hidden) continue;
                        if (!p->HasPerk(perk)) continue;
                        auto n = Str(perk->GetFullName());
                        if (!n.empty()) perks.push_back(n + " [" + ConsoleId(perk) + "]");
                        if (perks.size() >= 300) break;
                    }
                }
                j["perks"] = perks;
            }
            return j;
        });
    }

    GameTools::Result Crosshair(const json&) {
        return RunJob([]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            auto* pick = RE::CrosshairPickData::GetSingleton();
            if (!pick) return std::string("Crosshair data unavailable.");
            auto ref = pick->GetActiveTarget().get();
            if (!ref) return json{ { "target", nullptr }, { "note", "The player is not looking at anything that can be activated." } };
            json j;
            if (auto* actor = ref->As<RE::Actor>()) {
                j = ActorJson(actor, p);
                j["kind"] = "actor";
                return j;
            }
            j["name"] = Str(ref->GetDisplayFullName());
            if (auto* base = ref->GetBaseObject()) {
                j["base"] = Str(base->GetName());
                PutIds(j, "base_id", base);
                j["form_type"] = std::string(RE::FormTypeToString(base->GetFormType()));
                if (auto mat = MaterialOf(base); !mat.empty()) j["material"] = mat;
                if (base->Is(RE::FormType::Container)) j["locked"] = ref->IsLocked();
                if (base->Is(RE::FormType::Door)) j["locked"] = ref->IsLocked();
            }
            j["distance_m"] = std::round(ref->GetPosition().GetDistance(p->GetPosition()) / kUnitsPerMeter * 10.0f) / 10.0f;
            if (ref->IsCrimeToActivate()) j["owned_by_someone_else"] = true;
            return j;
        });
    }

    GameTools::Result RecentEvents(const json& a_args) {
        const int count = std::clamp(a_args.value("count", 30), 1, 150);
        auto entries = EventLog::Get().Recent(static_cast<std::size_t>(count));
        json arr = json::array();
        for (auto& e : entries) arr.push_back(std::format("[{}] {}", e.gameTime, e.text));
        json j;
        j["events"] = arr;
        if (entries.empty()) j["note"] = "Nothing recorded yet since the game was loaded.";
        return Ok(j);
    }


    // ---- searching the load order
    struct SearchHit {
        RE::TESForm* form;
        const char* kind;
    };

    template <class T>
    void SearchArray(const std::string& q, const char* kind, std::vector<SearchHit>& out, std::size_t limit) {
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) return;
        for (auto* f : dh->GetFormArray<T>()) {
            if (out.size() >= limit) return;
            if (!f) continue;
            const char* n = f->GetName();
            if (!n || !*n) continue;
            if (Lower(n).find(q) != std::string::npos) out.push_back({ f, kind });
        }
    }

    json BriefForm(RE::TESForm* f, const char* kind, RE::PlayerCharacter* p) {
        json j;
        j["name"] = Str(f->GetName());
        j["kind"] = std::string(kind) == "other" ? std::string(RE::FormTypeToString(f->GetFormType())) : std::string(kind);
        if (auto ed = EditorIdOf(f); !ed.empty()) j["editor_id"] = ed;
        if (auto mat = MaterialOf(f); !mat.empty()) j["material"] = mat;
        PutIds(j, "id", f);
        if (auto* s = f->As<RE::SpellItem>()) {
            j["type"] = SpellTypeName(s->GetSpellType());
            if (auto school = AVName(s->GetAssociatedSkill()); !school.empty()) j["school"] = school;
            if (auto* c = s->GetCostliestEffectItem()) j["main_effect"] = EffectDescription(c);
            if (p) j["player_knows"] = p->HasSpell(s);
        } else if (auto* w = f->As<RE::TESObjectWEAP>()) {
            j["type"] = WeaponTypeName(w->GetWeaponType());
            j["damage"] = w->GetAttackDamage();
        } else if (auto* a = f->As<RE::TESObjectARMO>()) {
            j["armor_rating"] = static_cast<int>(a->GetArmorRating());
            j["class"] = a->IsHeavyArmor() ? "heavy" : a->IsLightArmor() ? "light" : "clothing";
        } else if (auto* npc = f->As<RE::TESNPC>()) {
            if (npc->race) j["race"] = Str(npc->race->GetFullName());
        } else if (auto* perk = f->As<RE::BGSPerk>()) {
            if (p) j["player_has"] = p->HasPerk(perk);
        } else if (auto* q = f->As<RE::TESQuest>()) {
            j["editor_id"] = Str(q->GetFormEditorID());
            j["running"] = q->IsRunning();
        } else if (auto* b = f->As<RE::TESObjectBOOK>(); b && b->TeachesSpell()) {
            if (auto* s = b->GetSpell()) {
                j["teaches_spell"] = Str(s->GetName());
                j["teaches_spell_console_id"] = ConsoleId(s);
                if (p) j["player_knows_spell"] = p->HasSpell(s);
            }
        }
        return j;
    }

    GameTools::Result SearchGameData(const json& a_args) {
        const std::string query = Lower(a_args.value("query", std::string()));
        const std::string type = Lower(a_args.value("type", std::string("any")));
        const std::size_t limit = static_cast<std::size_t>(std::clamp(a_args.value("max", 25), 1, 100));
        if (query.size() < 2) return Error("Give a search text of at least 2 characters.");
        return RunJob([=]() -> std::variant<json, std::string> {
            if (!g_gameLoaded) return std::string(kNoGame);
            std::vector<SearchHit> hits;
            auto want = [&](std::string_view t) { return type == "any" || type == t; };
            if (want("spell")) SearchArray<RE::SpellItem>(query, "spell", hits, limit);
            if (want("weapon")) SearchArray<RE::TESObjectWEAP>(query, "weapon", hits, limit);
            if (want("armor")) SearchArray<RE::TESObjectARMO>(query, "armor", hits, limit);
            if (want("potion")) SearchArray<RE::AlchemyItem>(query, "potion/food/poison", hits, limit);
            if (want("ingredient")) SearchArray<RE::IngredientItem>(query, "ingredient", hits, limit);
            if (want("book")) SearchArray<RE::TESObjectBOOK>(query, "book", hits, limit);
            if (want("scroll")) SearchArray<RE::ScrollItem>(query, "scroll", hits, limit);
            if (want("shout")) SearchArray<RE::TESShout>(query, "shout", hits, limit);
            if (want("magic_effect")) SearchArray<RE::EffectSetting>(query, "magic effect", hits, limit);
            if (want("npc")) SearchArray<RE::TESNPC>(query, "npc", hits, limit);
            if (want("misc")) SearchArray<RE::TESObjectMISC>(query, "misc item", hits, limit);
            if (want("location")) SearchArray<RE::BGSLocation>(query, "location", hits, limit);
            if (want("quest")) {
                SearchArray<RE::TESQuest>(query, "quest", hits, limit);
                // Many quests have no name (radiant quests, brawls...): match their editor id too.
                if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                    for (auto* q : dh->GetFormArray<RE::TESQuest>()) {
                        if (hits.size() >= limit) break;
                        if (!q) continue;
                        const char* ed = q->GetFormEditorID();
                        if (!ed || !*ed || Lower(ed).find(query) == std::string::npos) continue;
                        if (std::none_of(hits.begin(), hits.end(), [q](const SearchHit& h) { return h.form == q; }))
                            hits.push_back({ q, "quest" });
                    }
                }
            }
            if (want("perk")) SearchArray<RE::BGSPerk>(query, "perk", hits, limit);
            // Everything else in the load order: any named record of any type, and editor ids.
            if (type == "any" || type == "other") {
                auto known = [&](RE::TESForm* f) { return std::any_of(hits.begin(), hits.end(), [f](const SearchHit& h) { return h.form == f; }); };
                {
                    const auto& [map, lock] = RE::TESForm::GetAllForms();
                    RE::BSReadLockGuard guard(lock);
                    if (map) {
                        for (auto& [id, f] : *map) {
                            if (hits.size() >= limit) break;
                            if (!f || f->AsReference()) continue;
                            const char* n = f->GetName();
                            if (!n || !*n || Lower(n).find(query) == std::string::npos) continue;
                            if (!known(f)) hits.push_back({ f, "other" });
                        }
                    }
                }
                {
                    const auto& [map, lock] = RE::TESForm::GetAllFormsByEditorID();
                    RE::BSReadLockGuard guard(lock);
                    if (map) {
                        for (auto& [ed, f] : *map) {
                            if (hits.size() >= limit) break;
                            if (!f || !ed.c_str() || Lower(ed.c_str()).find(query) == std::string::npos) continue;
                            if (!known(f)) hits.push_back({ f, "other" });
                        }
                    }
                }
            }
            auto* p = LoadedPlayer();
            json arr = json::array();
            for (auto& h : hits) arr.push_back(BriefForm(h.form, h.kind, p));
            json j;
            j["results"] = arr;
            if (hits.size() >= limit) j["note"] = "More results may exist; refine the query or the type.";
            return j;
        });
    }

    GameTools::Result FormDetails(const json& a_args) {
        const std::string idText = a_args.value("id", std::string());
        if (idText.empty()) return Error("Pass the id returned by another tool, e.g. \"Skyrim.esm|0x012EB7\".");
        return RunJob([=]() -> std::variant<json, std::string> {
            if (!g_gameLoaded) return std::string(kNoGame);
            auto* f = ParseFormId(idText);
            if (!f) return std::string("No form found with that id.");
            auto* p = LoadedPlayer();
            json j;
            j["name"] = Str(f->GetName());
            PutIds(j, "id", f);
            j["form_type"] = std::string(RE::FormTypeToString(f->GetFormType()));
            if (auto* file = f->GetFile(0)) j["added_by"] = std::string(file->GetFilename());
            if (auto* last = f->GetFile(-1); last && last != f->GetFile(0)) j["last_changed_by"] = std::string(last->GetFilename());
            if (auto ed = EditorIdOf(f); !ed.empty()) j["editor_id"] = ed;
            if (auto kws = KeywordList(f); !kws.empty()) j["keywords"] = kws;
            if (auto mat = MaterialOf(f); !mat.empty()) j["material"] = mat;
            if (auto rec = RecipesFor(f); !rec.empty()) j["crafted_or_improved_with"] = rec;
            if (!f->As<RE::TESObjectBOOK>()) {
                if (auto desc = DescriptionOf(f, 800); !desc.empty()) j["description"] = desc;
            }
            if (const auto v = f->GetGoldValue(); v >= 0 && !j.contains("value")) j["value"] = v;
            if (const auto w = f->GetWeight(); w >= 0.0f && !j.contains("weight")) j["weight"] = std::round(w * 10.0f) / 10.0f;

            if (auto* s = f->As<RE::SpellItem>()) {
                j.update(SpellJson(s, p, true));
                if (p) j["player_knows"] = p->HasSpell(s);
            } else if (auto* mi = f->As<RE::MagicItem>()) {
                j["type"] = SpellTypeName(mi->GetSpellType());
                j["effects"] = EffectsJson(mi);
            } else if (auto* w = f->As<RE::TESObjectWEAP>()) {
                j["type"] = WeaponTypeName(w->GetWeaponType());
                j["damage"] = w->GetAttackDamage();
                j["speed"] = w->weaponData.speed;
                j["reach"] = w->weaponData.reach;
                j["weight"] = w->GetWeight();
                j["value"] = w->GetGoldValue();
                if (w->formEnchanting) j["enchantment"] = EffectsJson(w->formEnchanting);
            } else if (auto* a = f->As<RE::TESObjectARMO>()) {
                j["armor_rating"] = static_cast<int>(a->GetArmorRating());
                j["class"] = a->IsHeavyArmor() ? "heavy" : a->IsLightArmor() ? "light" : "clothing";
                j["weight"] = a->GetWeight();
                j["value"] = a->GetGoldValue();
                if (a->formEnchanting) j["enchantment"] = EffectsJson(a->formEnchanting);
            } else if (auto* b = f->As<RE::TESObjectBOOK>()) {
                if (b->TeachesSpell()) {
                    if (auto* s = b->GetSpell()) j["teaches_spell"] = SpellJson(s, p, false);
                } else if (b->TeachesSkill()) {
                    j["teaches_skill"] = AVName(b->GetSkill());
                }
                if (auto text = DescriptionOf(b, 6000); !text.empty()) j["text"] = text;
                j["value"] = b->GetGoldValue();
            } else if (auto* e = f->As<RE::EffectSetting>()) {
                j["school"] = AVName(e->GetMagickSkill());
                j["minimum_skill"] = e->GetMinimumSkillLevel();
                j["description"] = Str(e->magicItemDescription.c_str());
            } else if (auto* npc = f->As<RE::TESNPC>()) {
                if (npc->race) j["race"] = Str(npc->race->GetFullName());
                if (npc->npcClass) j["class"] = Str(npc->npcClass->GetFullName());
                j["sex"] = npc->GetSex() == RE::SEX::kFemale ? "female" : "male";
                j["essential"] = npc->IsEssential();
                j["unique"] = npc->IsUnique();
            } else if (auto* sh = f->As<RE::TESShout>()) {
                json vars = json::array();
                for (auto& v : sh->variations) {
                    json e2;
                    if (v.word) e2["word"] = Str(v.word->GetFullName());
                    if (v.spell) e2["effects"] = EffectsJson(v.spell);
                    e2["cooldown_s"] = v.recoveryTime;
                    vars.push_back(std::move(e2));
                }
                j["words"] = vars;
            } else if (auto* am = f->As<RE::TESAmmo>()) {
                j["damage"] = am->GetRuntimeData().data.damage;
            } else if (auto* perk = f->As<RE::BGSPerk>()) {
                j["playable"] = perk->data.playable;
                if (p) j["player_has"] = p->HasPerk(perk);
                if (perk->nextPerk) PutIds(j, "next_rank_id", perk->nextPerk);
            } else if (auto* g = f->As<RE::TESGlobal>()) {
                j["value"] = g->value;
            } else if (auto* cont = f->As<RE::TESObjectCONT>()) {
                json items = json::array();
                for (std::uint32_t i = 0; i < cont->numContainerObjects && items.size() < 60; ++i) {
                    auto* co = cont->containerObjects[i];
                    if (co && co->obj) items.push_back(std::format("{} x {}", co->count, Str(co->obj->GetName()).empty() ? ConsoleId(co->obj) : Str(co->obj->GetName())));
                }
                j["contents"] = items;
            } else if (auto* q = f->As<RE::TESQuest>()) {
                j["editor_id"] = Str(q->GetFormEditorID());
                j["running"] = q->IsRunning();
                j["completed"] = q->IsCompleted();
                j["stage"] = q->GetCurrentStageID();
            } else if (auto* ref = f->As<RE::TESObjectREFR>()) {
                if (auto* base = ref->GetBaseObject()) {
                    j["base"] = Str(base->GetName());
                    PutIds(j, "base_id", base);
                }
                if (auto* actor = ref->As<RE::Actor>(); actor && p) j["actor"] = ActorJson(actor, p);
            }
            return j;
        });
    }

    GameTools::Result LookAtScreen(const json&) {
        if (!Config::Get().allowScreenshots) return Error("The player has turned off screenshots in Sage's settings.");
        if (!g_gameLoaded) return Error(kNoGame);
        std::string b64, err;
        if (!Screenshot::CaptureJpegBase64(Config::Get().screenshotMaxWidth, b64, err))
            return Error("Could not capture the screen: " + err);
        GameTools::Result r;
        r.text = "Screenshot of what the player sees right now (Sage's own chat window may be visible on top).";
        r.imageBase64 = std::move(b64);
        r.imageMime = "image/jpeg";
        return r;
    }

    json Schema(json a_props = json::object(), json a_required = json::array()) {
        json s;
        s["type"] = "object";
        s["properties"] = std::move(a_props);
        if (!a_required.empty()) s["required"] = std::move(a_required);
        return s;
    }

    // ---- console commands
    // Reading commands run at once. Anything else waits for the player's Run/Cancel in the chat
    // window. A few commands are always refused because they can break a save for good.
    struct ConsoleState {
        std::mutex lock;
        std::condition_variable cv;
        std::optional<GameTools::ConsoleRequest> pending;
        std::uint64_t nextId = 1;
        std::uint64_t answeredId = 0;
        bool answerRun = false;
        std::mutex fileLock;
    };
    ConsoleState& Cons() {
        static ConsoleState c;
        return c;
    }

    std::string Trim(std::string s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        return s;
    }

    enum class CmdKind { Read, Change, Blocked };

    CmdKind ClassifyCommand(const std::string& a_cmd, bool a_targetIsPlayer, std::string& a_why) {
        const std::string low = Lower(a_cmd);
        std::string first = low.substr(0, low.find(' '));
        std::string prefix, verb = first;
        if (auto dot = first.find('.'); dot != std::string::npos) {
            prefix = first.substr(0, dot);
            verb = first.substr(dot + 1);
        }
        const bool onPlayer = a_targetIsPlayer || prefix == "player" || prefix == "14" || prefix == "00000014";

        static const std::set<std::string> alwaysBlocked = {
            "qqq", "quitgame", "markfordelete", "killall", "load", "loadgame", "reloadscript", "resetinterior"
        };
        static const std::set<std::string> blockedOnPlayer = {
            "kill", "disable", "resetinventory", "removeallitems", "setrace", "sexchange", "delete", "resetai", "setunconscious", "setrestrained"
        };
        static const std::set<std::string> readOnly = {
            "sqv", "showquestvars", "sqs", "showqueststages", "sqo", "showquestobjectives", "sqt", "showquesttargets",
            "getstage", "getstagedone", "getav", "getactorvalue", "getbaseav", "getbaseactorvalue", "getpos", "getangle",
            "getlevel", "getrelationshiprank", "getincell", "getinfaction", "getfactionrank", "getitemcount", "hasperk",
            "hasspell", "getglobalvalue", "getgs", "getgamesetting", "getquestrunning", "getquestcompleted", "getdisabled",
            "getlocked", "getlocklevel", "getdead", "getisid", "getisrace", "getisref", "getdistance", "getscale",
            "getcombatstate", "getsleeping", "getsitting", "getunconscious", "getrestrained", "getcurrentaipackage",
            "getcurrentaiprocedure", "getcrimegold", "getcrime", "getdetected", "getlos", "getlineofsight", "getisplayablerace",
            "getisvoicetype", "getisclass", "getiscurrentweather", "getiscurrentpackage", "getvmquestvariable", "gvqv",
            "getvmscriptvariable", "gvsv", "sv", "showvars", "help", "show", "showglobal", "getpcmiscstat", "getisalerted",
            "getinworldspace", "getiscreature", "isinfaction", "getpermanentactorvalue", "getpav"
        };
        if (low.find('\n') != std::string::npos || low.find('\r') != std::string::npos) {
            a_why = "One command at a time, on one line.";
            return CmdKind::Blocked;
        }
        if (alwaysBlocked.contains(verb)) {
            a_why = std::format("'{}' is never allowed: it can quit the game, lose progress or break the save for good.", verb);
            return CmdKind::Blocked;
        }
        if (onPlayer && blockedOnPlayer.contains(verb)) {
            a_why = std::format("'{}' on the player is never allowed: it can kill, hide or reset the player character.", verb);
            return CmdKind::Blocked;
        }
        if (readOnly.contains(verb)) return CmdKind::Read;
        return CmdKind::Change;
    }

    void LogConsole(const std::string& a_line) {
        auto& c = Cons();
        std::lock_guard l(c.fileLock);
        std::ofstream f(Config::SageFolder() / "console_history.txt", std::ios::app);
        if (!f) return;
        const auto now = std::chrono::system_clock::now();
        const auto t = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
        localtime_s(&tm, &t);
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);
        f << "[" << stamp << "] " << a_line << "\n";
    }

    // Asks the player in the chat window; waits up to two minutes for Run or Cancel.
    std::optional<bool> AskPlayer(const std::string& a_cmd, const std::string& a_reason, const std::string& a_target) {
        auto& c = Cons();
        std::uint64_t id;
        {
            std::unique_lock l(c.lock);
            if (c.pending) return std::nullopt;   // another request is already waiting
            id = c.nextId++;
            c.pending = GameTools::ConsoleRequest{ id, a_cmd, a_reason, a_target };
        }
        const auto key = Input::KeyName(Config::Snapshot().chatKey);
        Chat::Get().Add(Chat::Role::System, std::format("Sage wants to run a console command: {}  (open the chat with {} to click Run or Cancel)", a_cmd, key));
        std::unique_lock l(c.lock);
        const bool answered = c.cv.wait_for(l, 120s, [&]() { return c.answeredId == id; });
        c.pending.reset();
        if (!answered) return std::optional<bool>{ false };
        return std::optional<bool>{ c.answerRun };
    }

    // Runs one console command on the game thread and returns what it printed. If the game does not get to it
    // within 10 seconds, the command is cancelled before it starts, so "nothing was run" stays true.
    std::optional<std::string> ExecuteConsole(const std::string& a_cmd, const std::string& a_target) {
        auto state = std::make_shared<std::atomic<int>>(0);   // 0 waiting, 1 started, 2 cancelled
        auto result = OnGameThread([a_cmd, a_target, state]() -> std::string {
            int expected = 0;
            if (!state->compare_exchange_strong(expected, 1)) return "!cancelled";
            auto* p = LoadedPlayer();
            if (!p) return "!" + std::string(kNoGame);
            RE::TESObjectREFR* ref = nullptr;
            if (a_target == "player") {
                ref = p;
            } else if (a_target == "crosshair") {
                if (auto* pick = RE::CrosshairPickData::GetSingleton()) ref = pick->GetActiveTarget().get().get();
                if (!ref) return "!The player is not looking at anything.";
            } else if (!a_target.empty()) {
                auto* f = ParseFormId(a_target);
                ref = f ? f->As<RE::TESObjectREFR>() : nullptr;
                if (!ref) return "!That target is not a reference in the world (use the console_id of a person or object nearby).";
            }
            auto* factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::Script>();
            auto* script = factory ? factory->Create() : nullptr;
            if (!script) return "!The console is not available.";
            auto* log = RE::ConsoleLog::GetSingleton();
            const std::string before = log && log->buffer.c_str() ? log->buffer.c_str() : "";
            script->SetCommand(a_cmd);
            script->CompileAndRun(ref);
            delete script;
            std::string after = log && log->buffer.c_str() ? log->buffer.c_str() : "";
            std::string out;
            if (after.size() >= before.size() && after.compare(0, before.size(), before) == 0) out = after.substr(before.size());
            else out = after.size() > 3000 ? after.substr(after.size() - 3000) : after;   // the console trimmed its text
            if (out.size() > 6000) out = out.substr(0, 6000) + "\n[...cut]";
            return out;
        }, 10000ms);
        if (!result) {
            int expected = 0;
            if (!state->compare_exchange_strong(expected, 2))   // it started just now: wait for it to finish
                result = std::string("!The game was slow: the command was started but Sage could not read its result. Check with another tool whether it worked.");
        }
        return result;
    }

    GameTools::Result ConsoleCommand(const json& a_args) {
        const auto cfg = Config::Snapshot();
        if (!cfg.allowConsole) return Error("Console commands are turned off in Sage's settings (Allow console commands).");
        if (!g_gameLoaded) return Error(kNoGame);
        std::string cmd = Trim(a_args.value("command", std::string()));
        const std::string reason = Trim(a_args.value("reason", std::string()));
        std::string target = Lower(Trim(a_args.value("target", std::string())));
        if (target == "none") target.clear();
        if (cmd.empty()) return Error("Give the console command to run.");
        if (cmd.size() > 300) return Error("That command is too long.");

        std::string why;
        const auto kind = ClassifyCommand(cmd, target == "player", why);
        if (kind == CmdKind::Blocked) {
            LogConsole(std::format("REFUSED  {}  ({})", cmd, why));
            return Error(why);
        }
        if (kind == CmdKind::Change) {
            auto answer = AskPlayer(cmd, reason, target);
            if (!answer) return Error("Another console command is already waiting for the player's answer.");
            if (!*answer) {
                LogConsole(std::format("CANCELLED  {}  (reason given: {})", cmd, reason));
                return Ok(json{ { "command", cmd }, { "ran", false }, { "note", "The player clicked Cancel (or did not answer within two minutes). Nothing was changed." } });
            }
        }
        auto out = ExecuteConsole(cmd, target);
        if (!out) return Error("The game did not answer in time (it may be loading or paused in a menu). Nothing was run.");
        if (!out->empty() && out->front() == '!') return Error(out->substr(1));
        LogConsole(std::format("{}  {}{}  (reason: {})\n    output: {}", kind == CmdKind::Read ? "READ" : "RAN ", cmd,
            target.empty() ? std::string() : " [target " + target + "]", reason.empty() ? "-" : reason,
            out->empty() ? std::string("(nothing printed)") : ReplaceAll(Trim(*out), "\n", "\n            ")));
        if (kind == CmdKind::Change) Chat::Get().Add(Chat::Role::System, "Console: ran " + cmd);
        json j;
        j["command"] = cmd;
        j["ran"] = true;
        j["output"] = Trim(*out);
        if (out->empty()) j["note"] = "The command printed nothing. Most commands that change things print nothing when they work; check the result with another tool if needed.";
        return Ok(j);
    }

    // ---- story, character and mod-awareness tools (generic: they see whatever any mod adds)

    const char* QuestTypeName(RE::QUEST_DATA::Type a_type) {
        using T = RE::QUEST_DATA::Type;
        switch (a_type) {
        case T::kMainQuest: return "main";
        case T::kMagesGuild: return "College of Winterhold";
        case T::kThievesGuild: return "Thieves Guild";
        case T::kDarkBrotherhood: return "Dark Brotherhood";
        case T::kCompanionsQuest: return "Companions";
        case T::kMiscellaneous: return "misc";
        case T::kDaedric: return "Daedric";
        case T::kSideQuest: return "side";
        case T::kCivilWar: return "civil war";
        case T::kDLC01_Vampire: return "Dawnguard";
        case T::kDLC02_Dragonborn: return "Dragonborn";
        default: return "other";
        }
    }

    std::string PathText(const std::filesystem::path& a_path) {   // UTF-8, never throws on unusual characters
        const auto u = a_path.generic_u8string();
        return std::string(u.begin(), u.end());
    }

    std::string ModOf(const RE::TESForm* a_form) {
        auto* file = a_form ? a_form->GetFile(0) : nullptr;
        return file ? std::string(file->GetFilename()) : std::string("(created in game)");
    }

    std::string FormName(RE::TESForm* a_form) {
        if (!a_form) return {};
        auto n = Str(a_form->GetName());
        if (n.empty()) n = Str(a_form->GetFormEditorID());
        return n;
    }

    bool IsBaseGameFile(const std::string& a_file) {
        const auto f = Lower(a_file);
        return f == "skyrim.esm" || f == "update.esm" || f == "dawnguard.esm" || f == "hearthfires.esm" || f == "dragonborn.esm" ||
               f == "unofficial skyrim special edition patch.esp" || f.starts_with("cc");
    }

    GameTools::Result StoryProgress(const json& a_args) {
        const bool includeMisc = a_args.value("include_misc", false);
        const std::string filter = Lower(a_args.value("name_contains", std::string()));
        const int maxCount = std::clamp(a_args.value("max", 80), 1, 300);
        return RunJob([=]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) return std::string("Data unavailable.");
            json done = json::array(), failed = json::array(), running = json::array();
            int total = 0;
            for (auto* q : dh->GetFormArray<RE::TESQuest>()) {
                if (!q) continue;
                const std::string name = Str(q->GetFullName());
                if (name.empty()) continue;
                const bool misc = q->GetType() == RE::QUEST_DATA::Type::kMiscellaneous;
                if (misc && !includeMisc) continue;
                if (!filter.empty() && Lower(name).find(filter) == std::string::npos) continue;
                const bool completed = q->IsCompleted();
                const bool isFailed = q->data.flags.all(RE::QuestFlag::kFailed);
                const bool isRunning = q->IsRunning() && !completed;
                bool shown = false;   // only quests the player actually met: a displayed, completed or failed objective
                for (auto* o : q->objectives)
                    if (o && o->state.get() != RE::QUEST_OBJECTIVE_STATE::kDormant) shown = true;
                if (!completed && !isFailed && !(isRunning && shown)) continue;
                if (!shown && !completed) continue;
                if (!shown && completed && q->GetType() == RE::QUEST_DATA::Type::kNone) continue;   // hidden helper quests
                if (++total > maxCount) continue;
                json e;
                e["quest"] = name;
                e["type"] = QuestTypeName(q->GetType());
                e["mod"] = ModOf(q);
                e["stage"] = q->GetCurrentStageID();
                PutIds(e, "id", q);
                if (isFailed) failed.push_back(std::move(e));
                else if (completed) done.push_back(std::move(e));
                else running.push_back(std::move(e));
            }
            json factions = json::array();
            p->VisitFactions([&](RE::TESFaction* f, std::int8_t rank) {
                if (!f || rank < 0) return false;
                auto n = FormName(f);
                if (n.empty()) return false;
                factions.push_back({ { "faction", n }, { "rank", rank }, { "mod", ModOf(f) }, { "console_id", ConsoleId(f) } });
                return factions.size() >= 150;
            });
            json j;
            j["completed_quests"] = done;
            j["failed_quests"] = failed;
            j["quests_in_progress"] = running;
            j["factions"] = factions;
            if (total > maxCount) j["note"] = std::format("{} quests matched, only {} listed: use name_contains to narrow down.", total, maxCount);
            j["how_to_read"] = "Factions are memberships (guilds, civil war side, Dawnguard or vampires, followers' factions...). "
                               "Quest stages tell how far a quest went: check get_form_details on the quest for its stages when a choice matters.";
            return j;
        });
    }

    GameTools::Result CharacterTraits(const json&) {
        return RunJob([]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            json j;
            if (auto* race = p->GetRace()) {
                j["race"] = FormName(race);
                j["race_mod"] = ModOf(race);
                bool vampire = false, werewolf = false;
                if (race->HasKeywordString("Vampire")) vampire = true;
                if (Lower(FormName(race)).find("vampire") != std::string::npos) vampire = true;
                if (Lower(FormName(race)).find("werewolf") != std::string::npos) werewolf = true;
                if (vampire) j["vampire"] = true;
                if (werewolf) j["in_werewolf_form"] = true;
            }
            // Passive abilities: race powers, standing stone, blessings, traits, religion, diseases, vampirism, lycanthropy...
            std::vector<RE::SpellItem*> spells;
            auto add = [&](RE::SpellItem* s) {
                if (s && std::find(spells.begin(), spells.end(), s) == spells.end()) spells.push_back(s);
            };
            if (auto* base = p->GetActorBase())
                if (auto* list = base->GetSpellList(); list && list->spells)
                    for (std::uint32_t i = 0; i < list->numSpells; ++i) add(list->spells[i]);
            if (auto* race = p->GetRace(); race && race->actorEffects && race->actorEffects->spells)
                for (std::uint32_t i = 0; i < race->actorEffects->numSpells; ++i) add(race->actorEffects->spells[i]);
            for (auto* s : p->GetActorRuntimeData().addedSpells) add(s);
            json abilities = json::array();
            for (auto* s : spells) {
                const auto t = s->GetSpellType();
                using T = RE::MagicSystem::SpellType;
                if (t != T::kAbility && t != T::kDisease && t != T::kAddiction && t != T::kPower && t != T::kLesserPower) continue;
                auto n = Str(s->GetName());
                if (n.empty()) continue;
                json e{ { "name", n }, { "kind", SpellTypeName(t) }, { "mod", ModOf(s) } };
                if (auto d = DescriptionOf(s, 300); !d.empty()) e["description"] = d;
                abilities.push_back(std::move(e));
                if (abilities.size() >= 80) break;
            }
            j["abilities_and_powers"] = abilities;
            // Perks added by mods (trait, birthsign, class and overhaul perks), grouped by mod.
            json byMod = json::object();
            if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                int n = 0;
                for (auto* perk : dh->GetFormArray<RE::BGSPerk>()) {
                    if (!perk || !p->HasPerk(perk)) continue;
                    const auto mod = ModOf(perk);
                    if (IsBaseGameFile(mod)) continue;
                    auto name = Str(perk->GetFullName());
                    if (name.empty()) continue;
                    byMod[mod].push_back(name);
                    if (++n >= 200) break;
                }
            }
            j["perks_from_mods"] = byMod;
            j["note"] = "Vanilla skill perks are in get_skills_and_perks. Abilities show standing stones, blessings, traits, "
                        "diseases and vampirism; their mod tells which overhaul added them.";
            return j;
        });
    }

    GameTools::Result ActorValues(const json& a_args) {
        const std::string who = Trim(a_args.value("actor", std::string("player")));
        const std::string filter = Lower(a_args.value("name_contains", std::string()));
        return RunJob([=]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            RE::Actor* a = p;
            if (!who.empty() && Lower(who) != "player") {
                auto* f = ParseFormId(who);
                a = f ? f->As<RE::Actor>() : nullptr;
                if (!a) return std::string("That id is not a loaded person or creature (use a console_id from get_nearby_actors).");
            }
            auto* owner = a->AsActorValueOwner();
            json arr = json::array();
            for (int i = 0; i < static_cast<int>(RE::ActorValue::kTotal); ++i) {
                const auto av = static_cast<RE::ActorValue>(i);
                const float cur = owner->GetActorValue(av);
                const float base = owner->GetBaseActorValue(av);
                const float perm = owner->GetPermanentActorValue(av);
                if (cur == 0.0f && base == 0.0f && perm == 0.0f) continue;
                std::string name = AVName(av);
                const std::string code = Str(RE::ActorValueList::GetActorValueName(av));
                if (name.empty()) name = code;
                if (name.empty()) continue;
                if (!filter.empty() && Lower(name).find(filter) == std::string::npos && Lower(code).find(filter) == std::string::npos) continue;
                json e{ { "name", name }, { "current", std::round(cur * 100.0f) / 100.0f }, { "base", std::round(base * 100.0f) / 100.0f } };
                if (perm != base) e["permanent_max"] = std::round(perm * 100.0f) / 100.0f;
                if (!code.empty() && code != name) e["console_name"] = code;
                arr.push_back(std::move(e));
            }
            json j;
            j["actor"] = ActorName(a);
            j["values"] = arr;
            j["note"] = "current = live value with every buff, debuff, perk and mod effect; base = before effects. "
                        "Read one with run_console_command 'getav <console_name>' if needed.";
            return j;
        });
    }

    GameTools::Result InstalledMods(const json& a_args) {
        const std::string filter = Lower(a_args.value("name_contains", std::string()));
        const int maxCount = std::clamp(a_args.value("max", 150), 1, 600);
        return RunJob([=]() -> std::variant<json, std::string> {
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) return std::string("Data unavailable.");
            json plugins = json::array();
            int total = 0;
            auto addPlugin = [&](const RE::TESFile* f, std::string a_index) {
                if (!f) return;
                ++total;
                std::string name(f->GetFilename());
                if (!filter.empty() && Lower(name).find(filter) == std::string::npos) return;
                if (static_cast<int>(plugins.size()) >= maxCount) return;
                plugins.push_back({ { "plugin", name }, { "load_order", std::move(a_index) } });
            };
            if (const auto* const* mods = std::as_const(*dh).GetLoadedMods())
                for (std::uint32_t i = 0; i < dh->GetLoadedModCount(); ++i)
                    if (mods[i]) addPlugin(mods[i], std::format("{:02X}", mods[i]->GetCompileIndex()));
            if (const auto* const* light = std::as_const(*dh).GetLoadedLightMods())
                for (std::uint32_t i = 0; i < dh->GetLoadedLightModCount(); ++i)
                    if (light[i]) addPlugin(light[i], std::format("FE{:03X}", light[i]->GetSmallFileCompileIndex()));
            json skse = json::array();
            std::error_code ec;
            for (std::filesystem::directory_iterator it("Data/SKSE/Plugins", ec), end; !ec && it != end; it.increment(ec)) {
                std::string ext = Lower(PathText(it->path().extension()));
                if (ext != ".dll") continue;
                std::string name = PathText(it->path().stem());
                if (!filter.empty() && Lower(name).find(filter) == std::string::npos) continue;
                skse.push_back(name);
                if (skse.size() >= 400) break;
            }
            json j;
            j["plugins_loaded"] = total;
            j["plugins"] = plugins;
            j["skse_plugins"] = skse;
            if (filter.empty() && total > maxCount) j["note"] = "Long list: use name_contains (for example \"survival\", \"reputation\", \"pilgrim\") to find a mod.";
            return j;
        });
    }

    // Reads a mod's settings: MCM Helper files (the player's choices and the defaults) and SKSE plugin ini/json/toml files.
    GameTools::Result ModSettings(const json& a_args) {
        const std::string query = Lower(Trim(a_args.value("mod", std::string())));
        if (query.size() < 3) return Error("Give at least 3 letters of the mod's name, for example \"survival\" or \"reputation\".");
        struct Found {
            std::filesystem::path path;
            std::string kind;
        };
        std::vector<Found> found;
        auto scan = [&](const std::filesystem::path& a_dir, const char* a_kind, bool a_recursive) {
            std::error_code ec;
            if (!std::filesystem::exists(a_dir, ec)) return;
            auto consider = [&](const std::filesystem::directory_entry& e) {
                std::error_code ec2;
                if (!e.is_regular_file(ec2)) return;
                const auto ext = Lower(PathText(e.path().extension()));
                if (ext != ".ini" && ext != ".json" && ext != ".toml" && ext != ".yaml") return;
                const auto rel = Lower(PathText(e.path().lexically_relative(a_dir)));
                if (rel.find(query) == std::string::npos) return;
                if (found.size() < 40) found.push_back({ e.path(), a_kind });
            };
            if (a_recursive) {
                for (std::filesystem::recursive_directory_iterator it(a_dir, ec), end; !ec && it != end; it.increment(ec))
                    if (it.depth() <= 2) consider(*it);
            } else {
                for (std::filesystem::directory_iterator it(a_dir, ec), end; !ec && it != end; it.increment(ec)) consider(*it);
            }
        };
        scan("Data/MCM/Settings", "MCM settings chosen by the player", false);
        scan("Data/MCM/Config", "MCM defaults", true);
        scan("Data/SKSE/Plugins", "SKSE plugin settings", true);
        if (found.empty()) return Error("No settings file found for \"" + query + "\". Use list_installed_mods to check the mod's exact name.");
        json files = json::array();
        std::string content;
        std::size_t budget = 6000;
        for (const auto& f : found) {
            json e{ { "file", PathText(f.path.lexically_relative("Data")) }, { "kind", f.kind } };
            std::error_code ec;
            const auto size = std::filesystem::file_size(f.path, ec);
            if (!ec && size < 200000 && budget > 200) {
                std::ifstream in(f.path, std::ios::binary);
                std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (text.size() > budget) text = text.substr(0, budget) + "\n[...cut]";
                budget -= std::min(budget, text.size());
                e["content"] = text;
            }
            files.push_back(std::move(e));
        }
        json j;
        j["files"] = files;
        j["note"] = "MCM Settings files hold only what the player changed; anything missing uses the MCM Config default.";
        return Ok(j);
    }

    GameTools::Result DialogueNow(const json& a_args) {
        const int count = std::clamp(a_args.value("lines", 20), 1, 40);
        auto snap = OnGameThread([]() { return Dialogue::Read(); });
        json j;
        if (!snap) return Error("The game did not answer in time.");
        j["dialogue_open"] = snap->open;
        if (snap->open) {
            j["talking_to"] = snap->speaker;
            json opts = json::array();
            for (const auto& o : snap->options) {
                json e{ { "text", o.text } };
                if (!o.quest.empty()) e["quest"] = o.quest;
                if (o.questChoice) e["quest_choice"] = true;
                opts.push_back(std::move(e));
            }
            j["options_on_screen"] = opts;
        }
        j["recent_lines"] = Dialogue::RecentLines(static_cast<std::size_t>(count));
        return Ok(j);
    }

    GameTools::Result Followers(const json&) {
        return RunJob([]() -> std::variant<json, std::string> {
            auto* p = LoadedPlayer();
            if (!p) return std::string(kNoGame);
            auto* lists = RE::ProcessLists::GetSingleton();
            if (!lists) return std::string("Actor list unavailable.");
            json arr = json::array();
            for (auto& handle : lists->highActorHandles) {
                auto ptr = handle.get();
                auto* a = ptr.get();
                if (!a || a == p || a->IsDead() || !a->IsPlayerTeammate()) continue;
                json e = ActorJson(a, p);
                auto* owner = a->AsActorValueOwner();
                e["level"] = a->GetLevel();
                e["health"] = std::format("{}/{}", static_cast<int>(owner->GetActorValue(RE::ActorValue::kHealth)),
                    static_cast<int>(owner->GetPermanentActorValue(RE::ActorValue::kHealth)));
                arr.push_back(std::move(e));
                if (arr.size() >= 20) break;
            }
            json j;
            j["followers"] = arr;
            j["note"] = "Followers, summons that follow the player and other teammates nearby. Followers far away are not listed.";
            return j;
        });
    }

    GameTools::Result FindGlobals(const json& a_args) {
        const std::string query = Lower(Trim(a_args.value("name_contains", std::string())));
        if (query.size() < 3) return Error("Give at least 3 letters of the variable's name.");
        return RunJob([=]() -> std::variant<json, std::string> {
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) return std::string("Data unavailable.");
            json arr = json::array();
            for (auto* g : dh->GetFormArray<RE::TESGlobal>()) {
                if (!g) continue;
                const std::string id = Str(g->GetFormEditorID());
                if (id.empty() || Lower(id).find(query) == std::string::npos) continue;
                arr.push_back({ { "name", id }, { "value", g->value }, { "mod", ModOf(g) }, { "console_id", ConsoleId(g) } });
                if (arr.size() >= 60) break;
            }
            json j;
            j["globals"] = arr;
            j["note"] = "Global variables are where many mods keep their state (reputation, devotion, counters, settings).";
            return j;
        });
    }

    std::vector<GameTools::Tool> BuildTools() {
        std::vector<GameTools::Tool> t;
        t.push_back({ "get_player_status",
            "The player's current state: name, race, level, health/magicka/stamina (current/max), gold, carry weight, armor rating, resistances, "
            "equipped weapons/spells, worn gear, combat/sneak state and every active magic effect (buffs, debuffs, diseases) with time left.",
            Schema(), PlayerStatus });
        t.push_back({ "get_location",
            "Where the player is: location name, cell, worldspace, interior or exterior, coordinates, in-game date and time, and weather.",
            Schema(), Location });
        t.push_back({ "get_nearby_actors",
            "People and creatures near the player, closest first: name, race, level, class, distance in meters, health %, hostile or not, "
            "who they are fighting, follower/essential/guard flags, what they hold in each hand and what spell they are casting.",
            Schema({ { "radius_m", { { "type", "number" }, { "description", "Search radius in meters (default 60, max 500)" } } },
                     { "include_dead", { { "type", "boolean" }, { "description", "Include dead bodies (default false)" } } },
                     { "max", { { "type", "integer" }, { "description", "Maximum actors to list (default 25)" } } } }),
            NearbyActors });
        t.push_back({ "get_quests",
            "Quests in the player's journal that are in progress, with their current objectives; the tracked quest is marked.",
            Schema({ { "include_misc", { { "type", "boolean" }, { "description", "Include miscellaneous objectives (default true)" } } } }),
            Quests });
        t.push_back({ "get_inventory",
            "Items the player carries with count, value, weight and whether equipped; potions/poisons/food include their effects; "
            "spell tomes include the spell they teach, its console_id and whether the player already knows it. Every item has a console_id for console commands.",
            Schema({ { "category", { { "type", "string" }, { "enum", { "all", "weapons", "armor", "potions", "poisons", "food", "ingredients", "scrolls", "books", "soulgems", "ammo", "keys", "misc" } } } },
                     { "name_contains", { { "type", "string" }, { "description", "Only items whose name contains this text" } } },
                     { "max", { { "type", "integer" }, { "description", "Maximum items to list (default 120)" } } } }),
            Inventory });
        t.push_back({ "get_spells",
            "Spells, powers and shouts the player knows, with school, level, magicka cost, casting type and main effect.",
            Schema({ { "details", { { "type", "boolean" }, { "description", "Include every effect with magnitude/duration/area (longer output)" } } } }),
            Spells });
        t.push_back({ "get_skills_and_perks",
            "The player's 18 skill levels and the perks they have taken (each perk with its console_id in brackets).",
            Schema({ { "include_perks", { { "type", "boolean" }, { "description", "List perks too (default true)" } } } }),
            SkillsAndPerks });
        t.push_back({ "get_crosshair_target",
            "What the player is looking at right now (the object or person under the crosshair).",
            Schema(), Crosshair });
        t.push_back({ "get_recent_events",
            "A log of recent events since the game was loaded: fights started, kills, deaths nearby, places entered, level-ups, skill increases, spells learned, items received.",
            Schema({ { "count", { { "type", "integer" }, { "description", "How many recent events (default 30)" } } } }),
            RecentEvents });
        t.push_back({ "search_game_data",
            "Search everything in the player's load order (base game and all mods) by name: spells, weapons, armor, potions, ingredients, books, "
            "scrolls, shouts, magic effects, NPCs, misc items, locations, quests (also by editor id, e.g. DGIntimidateQuest), perks, and with type any/other "
            "every other named record (keywords, factions, races, globals, ammo, keys, activators...) and editor ids. "
            "Each result has an id for get_form_details and a console_id to use in console commands (e.g. player.addspell <console_id>); spell tomes also give the spell they teach.",
            Schema({ { "query", { { "type", "string" }, { "description", "Text to find in names" } } },
                     { "type", { { "type", "string" }, { "enum", { "any", "spell", "weapon", "armor", "potion", "ingredient", "book", "scroll", "shout", "magic_effect", "npc", "misc", "location", "quest", "perk", "other" } } } },
                     { "max", { { "type", "integer" }, { "description", "Maximum results (default 25)" } } } },
                { "query" }),
            SearchGameData });
        t.push_back({ "get_form_details",
            "Full details of one game record by id (from another tool), any type: keywords, material, how it is crafted or improved (station and "
            "ingredients), description, value and weight; spell effects and costs, weapon/armor stats and enchantments, what a book teaches and its "
            "full text, perk rank chain, ammo damage, global values, container contents, NPC race/class, shout words, quest state, "
            "which mod added it and which mod last changed it.",
            Schema({ { "id", { { "type", "string" }, { "description", "The id field from another tool's result (plugin|local id)" } } } }, { "id" }),
            FormDetails });
        t.push_back({ "get_story_progress",
            "The player's story so far, live from the save: completed, failed and in-progress quests from the base game and every mod "
            "(with quest type and the mod that added it), and every faction the player belongs to with rank (guilds, civil war side, "
            "Dawnguard or vampires, mod factions). Use it for 'what have I done', choices already made, and roleplay advice.",
            Schema({ { "name_contains", { { "type", "string" }, { "description", "Only quests whose name contains this text" } } },
                     { "include_misc", { { "type", "boolean" }, { "description", "Include miscellaneous quests (default false)" } } },
                     { "max", { { "type", "integer" }, { "description", "Maximum quests to list (default 80)" } } } }),
            StoryProgress });
        t.push_back({ "get_character_traits",
            "Who the player character is, live: race, vampire or werewolf, every passive ability, power and disease on them (standing stone, "
            "blessings, traits, religion, birthsign, racial powers) and the perks added by mods (traits, classes, perk overhauls), each with the mod it comes from.",
            Schema(), CharacterTraits });
        t.push_back({ "get_actor_values",
            "Every actor value of the player or a nearby person, live: current value with all buffs and effects, base value, maximum "
            "(health, magicka, stamina, skills, resistances, speed, carry weight, regeneration, and values mods use).",
            Schema({ { "actor", { { "type", "string" }, { "description", "'player' (default) or the console_id of a nearby person" } } },
                     { "name_contains", { { "type", "string" }, { "description", "Only values whose name contains this text" } } } }),
            ActorValues });
        t.push_back({ "list_installed_mods",
            "The player's load order: plugins (.esp/.esm/.esl) with their load-order index, and SKSE plugins. Use it to know which "
            "overhauls and frameworks are installed before giving advice that depends on them.",
            Schema({ { "name_contains", { { "type", "string" }, { "description", "Only mods whose file name contains this text" } } },
                     { "max", { { "type", "integer" }, { "description", "Maximum plugins to list (default 150)" } } } }),
            InstalledMods });
        t.push_back({ "read_mod_settings",
            "Read a mod's settings files (MCM menus and SKSE plugin .ini/.json/.toml) to know how the player configured an overhaul.",
            Schema({ { "mod", { { "type", "string" }, { "description", "Part of the mod's name, e.g. 'survival', 'reputation', 'experience'" } } } }, { "mod" }),
            ModSettings });
        t.push_back({ "get_dialogue",
            "The conversation right now: who the player is talking to, the dialogue options on screen (marked when they belong to a "
            "quest) and the recent lines heard in conversations.",
            Schema({ { "lines", { { "type", "integer" }, { "description", "How many recent lines (default 20)" } } } }),
            DialogueNow });
        t.push_back({ "get_followers",
            "The player's followers and other teammates nearby: name, race, level, health, distance and what they hold.",
            Schema(), Followers });
        t.push_back({ "find_global_variables",
            "Find global variables by name and read their live values. Many mods keep their state there (reputation, devotion, "
            "survival needs, counters, mod settings).",
            Schema({ { "name_contains", { { "type", "string" }, { "description", "Part of the variable's editor id" } } } }, { "name_contains" }),
            FindGlobals });
        t.push_back({ "run_console_command",
            "Run one Skyrim console command for the player and read what it printed. Commands that only read information (sqv, getstage, getav, "
            "getpos, hasperk, help...) run at once. Anything that changes the game (player.addspell, additem, setstage, moveto, setav...) shows the "
            "player a Run/Cancel box first: always give a short reason in the player's language. Use console_id values from the other tools "
            "(e.g. player.addspell <console_id of the spell>), never plugin|local ids. Some commands are always refused (qqq, markfordelete, killall, load, and "
            "kill/disable/reset on the player). Run one command per call.",
            Schema({ { "command", { { "type", "string" }, { "description", "The command exactly as typed in the console, e.g. 'player.addspell <console_id from another tool>' or 'sqv <quest editor id>'" } } },
                     { "reason", { { "type", "string" }, { "description", "Short reason shown to the player in the Run/Cancel box" } } },
                     { "target", { { "type", "string" }, { "description", "Optional: 'player', 'crosshair' (what the player looks at), or the console_id of a nearby person/object. Same as selecting it in the console first." } } } },
                { "command" }),
            ConsoleCommand });
        t.push_back({ "look_at_screen",
            "Take a screenshot of the game and look at it: what the player sees right now (scenery, enemies, menus, the map). "
            "Use it when the question is about something visual or the other tools are not enough.",
            Schema(), LookAtScreen });
        return t;
    }
}

namespace GameTools {
    const std::vector<Tool>& All() {
        static const std::vector<Tool> tools = BuildTools();
        return tools;
    }

    const Tool* Find(std::string_view a_name) {
        for (auto& t : All())
            if (t.name == a_name) return &t;
        return nullptr;
    }

    void SetGameLoaded(bool a_loaded) { g_gameLoaded = a_loaded; }

    std::optional<ConsoleRequest> PendingConsoleRequest() {
        auto& c = Cons();
        std::lock_guard l(c.lock);
        return c.pending;
    }

    void AnswerConsoleRequest(std::uint64_t a_id, bool a_run) {
        auto& c = Cons();
        {
            std::lock_guard l(c.lock);
            if (!c.pending || c.pending->id != a_id) return;
            c.answeredId = a_id;
            c.answerRun = a_run;
        }
        c.cv.notify_all();
    }
    bool IsGameLoaded() { return g_gameLoaded; }

    std::string ContextSnapshot() {
        auto r = OnGameThread([]() -> std::string {
            auto* p = LoadedPlayer();
            if (!p) return "No game loaded (main menu or loading screen).";
            Config::SetPlayerName(Str(p->GetName()));   // picks the bio of the character being played
            std::string loc;
            if (auto* l = p->GetCurrentLocation()) loc = Str(l->GetFullName());
            if (loc.empty())
                if (auto* cell = p->GetParentCell()) loc = Str(cell->GetFullName());
            if (loc.empty())
                if (auto* ws = p->GetWorldspace()) loc = Str(ws->GetFullName());
            int hostiles = 0;
            if (auto* lists = RE::ProcessLists::GetSingleton()) {
                for (auto& h : lists->highActorHandles) {
                    auto a = h.get();
                    if (a && !a->IsDead() && a->IsHostileToActor(p) && a->GetPosition().GetDistance(p->GetPosition()) < 4000.0f) hostiles++;
                }
            }
            return std::format("{} | {} | HP {}/{}, MP {}/{}, SP {}/{} | level {} | {}{}{}",
                DateText(), loc.empty() ? "unknown place" : loc,
                static_cast<int>(AVCurrent(p, RE::ActorValue::kHealth)), static_cast<int>(AVMax(p, RE::ActorValue::kHealth)),
                static_cast<int>(AVCurrent(p, RE::ActorValue::kMagicka)), static_cast<int>(AVMax(p, RE::ActorValue::kMagicka)),
                static_cast<int>(AVCurrent(p, RE::ActorValue::kStamina)), static_cast<int>(AVMax(p, RE::ActorValue::kStamina)),
                p->GetLevel(),
                p->IsInCombat() ? "IN COMBAT" : "not in combat",
                hostiles > 0 ? std::format(", {} hostile(s) within 57 m", hostiles) : std::string(),
                p->IsSneaking() ? ", sneaking" : "");
        });
        return r.value_or("Game state unavailable right now.");
    }
}
